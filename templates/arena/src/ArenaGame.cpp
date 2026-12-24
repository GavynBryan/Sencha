#include "ArenaGame.h"

#include "ArenaScore.h"
#include "ArenaScoreboard.h"
#include "samples/turret/TurretSample.h"

#include <abilities/AbilityKit.h>
#include <app/PauseMenu.h>
#include <authored/WorldVocabulary.h>
#include <core/assets/AssetLease.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <ecs/World.h>
#include <logic/Responses.h>
#include <logic/ResponsesSystem.h>
#include <participant/ParticipantLifecycle.h>
#include <pawn/FirstPersonCameraSystem.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnSteeringSystem.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <app/GeneratedRegistration.h>
#include <controller/ControllerRegistration.h>
#include <controller/LocalLookFollowSystem.h>
#include <controller/LookIntegrationSystem.h>
#include <core/config/EngineConfig.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <movement/MovementRegistration.h>
#include <net/PeerCommandRuntime.h>
#include <participant/ParticipantLifecycle.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <cstdio>
#include <span>
#include <string>
#include <vector>

void ArenaGame::OnConfigure(GameConfigureContext& ctx)
{
    // The name is the game's identity to the host -- its window, its saved
    // settings' namespace -- so it is the game's to state, not the host's to
    // guess.
    ctx.Config.App.Name = "Sencha Arena Template";
}

void ArenaGame::OnRegisterComponents(ComponentRegistrar& registrar)
{
    RegisterGeneratedComponents(registrar);
}

void ArenaGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();

    // Gameplay owns the mouse while it is being played. A standing request,
    // stated once: the shell releases the pointer while a menu is up and takes
    // it back on resume, and the platform layer drops it on focus loss, so
    // nothing here has to notice any of that happening.
    engine.SetPointerCaptured(true);

    Session = &engine.Services().Add<ArenaSessionPolicy>(engine, engine.Logging().GetLogger<ArenaGame>());
    Session->Open();

    // Where a player's body comes from: the pawn kit spawns data/pawn.sdata's
    // prefab at the level's start once the level has arrived.
    Pawns = &AddPawnKit(engine);

    InstallTurretSample(engine, *Session);
    InstallScore(engine);

    // A dedicated host has nobody at a keyboard, so it is told how to serve
    // rather than how to play.
    std::printf("Sencha arena template\n");
    std::printf("  Load a map: +map levels/arena_room\n");
    if (GetEngine().Config().Runtime.HasLocalPlayer)
        std::printf("  Right mouse: look | WASD: move | Space: jump\n");
    else
        std::printf("  Host a session: +host [port] | see net_status, net_zones\n");
}

void ArenaGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPhysics(ctx.Schedule);

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session->Assets().DataAssets,
                            &GetEngine().Logging());
    RegisterControllerSystems(ctx.Schedule);
    RegisterNetSystems(ctx.Schedule, GetEngine().PeerCommands(),
                       GetEngine().Prediction(), GetEngine().Interpolation(),
                       GetEngine().NetClock());
    RegisterPawnSteering(ctx.Schedule, GetEngine().Logging().GetLogger<ArenaGame>());

    RegisterTurretSampleSystems(GetEngine(), ctx.Schedule);
    if (VerbDispatcher* verbs = GetEngine().TryVerbs())
    {
        RegisterArenaScoreSystem(ctx.Schedule, *Score, *verbs, GetEngine().TryAuthoredEvents(),
                                 GetEngine().Logging().GetLogger<ArenaGame>());
    }

    // The body lands, takes this machine's look, and is looked through.
    RegisterPawnSystems(ctx.Schedule, *Pawns);
    ctx.Schedule.Register<LocalLookFollowSystem>();
    RegisterFirstPersonCamera(ctx.Schedule, GetEngine().Logging().GetLogger<ArenaGame>());
}

void ArenaGame::OnShutdown(GameShutdownContext&)
{
    // The lease goes while the cache it came from exists.
    ShellBindingsAsset.Reset();
}

// The names this game adds to a World's catalog. Registration only: the
// runtime host calls this before content resolves a name, and the editor calls
// it for every document, and neither gets an implementation from it.
void ArenaGame::OnRegisterVocabulary(World& world)
{
    InstallPawnVocabulary(world);
    (void)DeclareGeneratedVocabulary(world, "arena");
}

namespace
{
constexpr std::string_view kArenaBindingsPath = "asset://data/arena.bindings.sdata";
constexpr std::string_view kShellAwardBinding = "arena.award_red";

// How many responses in the level took the request.
std::uint32_t RequestAward(ResponsesSystem& responses, const World& world)
{
    std::uint32_t admitted = 0;
    const ArenaAwardRequestedEvent request{ .Instigator = LocalParticipantOf(world) };
    world.ForEachComponent<Responses>(
        [&](EntityId entity, const Responses&) { admitted += responses.Deliver(entity, request); });
    return admitted;
}
}

// Two ways to one verb: the shell's entry invokes the game's own binding, and
// the console's request is answered by whatever the level says answers it.
void ArenaGame::InstallScore(Engine& engine)
{
    VerbDispatcher* verbs = engine.TryVerbs();
    if (verbs == nullptr)
        return;
    Logger& log = engine.Logging().GetLogger<ArenaGame>();
    Score = &engine.Services().Add<ArenaScoreOperation>();
    engine.Services().AddQueriesOf<ArenaScoreboard>();

    // The game's bindings beside the engine's, in the set the shell's entries
    // address. Resolved now, against the runtime catalog: every argument here
    // is a constant.
    AssetLease lease = Session->Assets().Assets.LoadLease(kArenaBindingsPath, AssetType::Data);
    if (lease.IsValid())
    {
        ShellBindingsAsset = DataAssetCacheHandle(
            &Session->Assets().DataAssets, DataAssetHandle::FromToken(lease.OpaqueToken()));
        std::vector<std::string> errors;
        engine.ShellBindings().AppendFrom(Session->Assets().DataAssets,
                                          ShellBindingsAsset.GetToken(),
                                          engine.ShellBindingEnvironment(), errors);
        for (const std::string& error : errors)
            log.Error("{}", error);
    }
    else
    {
        log.Warn("'{}' did not load; the menu offers no award", kArenaBindingsPath);
    }

    if (PauseMenu* menu = engine.TryPauseMenu();
        menu != nullptr && engine.ShellBindings().Find(kShellAwardBinding) != nullptr)
    {
        const PauseCommandId award = menu->Model().Add("Award red a point", {});
        (void)menu->Model().SetBinding(award, MakeVerbBindingKey(kShellAwardBinding));
        (void)menu->Model().MoveBefore(award, kPauseExit);
    }

    engine.Console().Registry().RegisterCommand({
        .Name = "award",
        .Owner = "game",
        .Usage = "award",
        .Help = "Ask the level for an award; it says what is awarded.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string>) {
            ConsoleResult result;
            ResponsesSystem* responses = engine.Schedule().Get<ResponsesSystem>();
            if (responses == nullptr || RequestAward(*responses, engine.World().Entities()) == 0)
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("no response in the loaded level took arena.award_requested");
                return result;
            }
            result.Info("award requested");
            return result;
        },
    });

    engine.Console().Registry().RegisterCommand({
        .Name = "score",
        .Owner = "game",
        .Usage = "score",
        .Help = "Print the arena scoreboard.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string>) {
            ConsoleResult result;
            const World& world = engine.World().Entities();
            std::int32_t red = 0;
            std::int32_t blue = 0;
            if (world.IsRegistered<ArenaScoreboard>())
            {
                world.ForEachComponent<ArenaScoreboard>(
                    [&](EntityId, const ArenaScoreboard& board) {
                        red = board.Red;
                        blue = board.Blue;
                    });
            }
            result.Info("red " + std::to_string(red) + ", blue " + std::to_string(blue));
            return result;
        },
    });
}

// This game's data vocabulary, registered into whichever registries are asking:
// the engine's content stack at startup, and the data editor's.
void ArenaGame::OnRegisterDataAssetTypes(DataAssetTypeRegistry& types,
                                            DataSchemaRegistry& schemas)
{
    RegisterArenaDataTypes(types, schemas);
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static ArenaGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
