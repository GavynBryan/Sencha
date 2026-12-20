#include "FpsGame.h"

#include "FpsSteeringSystem.h"
#include "PawnCameraSystem.h"
#include "PawnSpawn.h"

#include <abilities/AbilityKit.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <core/console/ConsoleService.h>
#include <controller/ControllerRegistration.h>
#include <controller/LookIntegrationSystem.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <inventory/InventoryKit.h>
#include <movement/MovementRegistration.h>
#include <navigation/NavAgentRegistration.h>
#include <participant/ParticipantLifecycle.h>
#include <save/SavedGames.h>
#include <perception/PerceptionRegistration.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <cassert>
#include <cstdio>

FpsSessionPolicy& FpsGame::Session()
{
    assert(SessionState.has_value() && "OnStart composes the session before anything asks");
    return *SessionState;
}

void FpsGame::OnConfigure(GameConfigureContext& ctx)
{
    // The name is the game's identity to the host -- its window, its saved
    // settings' namespace -- so it is the game's to state, not the host's to
    // guess.
    ctx.Config.App.Name = "Sencha FPS Template";
}

void FpsGame::OnRegisterVocabulary(World& world)
{
    InstallInventoryVocabulary(world);
}

void FpsGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();

    // Gameplay owns the mouse while it is being played. A standing request,
    // stated once: the shell releases the pointer while a menu is up and takes
    // it back on resume, and the platform layer drops it on focus loss, so
    // nothing here has to notice any of that happening.
    engine.SetPointerCaptured(true);

    SessionState.emplace(engine, engine.Logging().GetLogger<FpsGame>());
    SessionState->Open();
    engine.Saves().KeepLevelState();

    // What a participant is in this game, and where its body comes from. The
    // engine runs the lifecycle -- admit, compose, ask for a body, bind it,
    // reap on departure -- and holds a prefab request until its body lands and
    // is assigned. What only this game can answer is which prefab and where it
    // stands.
    Logger& log = engine.Logging().GetLogger<FpsGame>();
    Bodies.emplace(
        engine.World().Entities(), engine.Spawns(), log,
        [this, &log](const World& world, EntityId participant) {
            return ChoosePawnSpawn(world, participant, Session().GameSettings(), log);
        },
        [&engine](EntityId participant, EntityId body) {
            return engine.AssignParticipantBody(participant, body);
        },
        [&log](World& world, EntityId participant, EntityId root) {
            PreparePawn(world, participant, root, log);
        });
    engine.Participants().ProvideBody =
        [this](World&, EntityId participant) {
            Bodies->StartSpawn(participant);
            return EntityId{};
        };

    // A dedicated host has nobody at a keyboard, so it is told how to serve
    // rather than how to play.
    std::printf("Sencha FPS template\n");
    std::printf("  Load a map: +map levels/<name>\n");
    std::printf("  Load a world: +world <name>\n");
    std::printf("  Right mouse: look | WASD: move | Space: jump\n");
}

void FpsGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPhysics(ctx.Schedule);
    // Sight answers occlusion through the physics world, so it follows it.
    RegisterPerception(ctx.Schedule, &GetEngine().Console().Registry());
    // After physics, which owns the shape cache the loaded content's collision
    // goes into and the movers the streaming correction writes through.
    Session().RegisterSystems(ctx);

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session().Assets().DataAssets,
                            &GetEngine().Logging());
    RegisterControllerSystems(ctx.Schedule);
    RegisterInventorySystems(ctx.Schedule);
    ctx.Schedule.Register<FpsSteeringSystem>();

    // Everything that reads actions runs after they are resolved: the aim
    // integrates on the frame snapshot, the character steers on the tick record
    // along the orientation that produced.
    ctx.Schedule.After<LookIntegrationSystem, InputActionResolveSystem>();
    ctx.Schedule.After<FpsSteeringSystem, LookIntegrationSystem>();
    ctx.Schedule.After<FpsSteeringSystem, InputActionResolveSystem>();
    OrderMovementAfterInput<FpsSteeringSystem>(ctx.Schedule);

    // Anything placed with a Nav Agent walks where it is sent (nav.agent.goto);
    // the player's own pawn is steered by input instead.
    RegisterNavigationAgents(ctx.Schedule, GetEngine().World(), &GetEngine().Jobs(),
                             &Session().Assets().DataAssets, &GetEngine().Console().Registry());

    // Waits on content with no session, and on the authority with one: either
    // way its first act each frame is to ask where this player's pawn comes
    // from.
    {
        Logger& log = GetEngine().Logging().GetLogger<FpsGame>();
        PawnCameraSystem& camera = ctx.Schedule.Register<PawnCameraSystem>();
        camera.Owner = &GetEngine();
        camera.Log = &GetEngine().Logging().GetLogger<FpsGame>();
        if (const PhysicsStepSystem* physics = ctx.Schedule.Get<PhysicsStepSystem>())
            camera.Physics = &physics->GetSimulation();
        SessionPlayerSystem& players = ctx.Schedule.Register<SessionPlayerSystem>();
        players.Owner = &GetEngine();
        players.Log = &log;

        // Settles pending scene spawns before the session presents bodies, so
        // a pawn that lands this frame is followed this frame.
        SpawnSettlementSystem& settlement =
            ctx.Schedule.Register<SpawnSettlementSystem>();
        settlement.Owner = &GetEngine();
        settlement.Log = &log;
        settlement.Bodies = &*Bodies;
        ctx.Schedule.After<SessionPlayerSystem, SpawnSettlementSystem>();
    }
}

void FpsGame::OnShutdown(GameShutdownContext&)
{
    GetEngine().SetPointerCaptured(false);
    // The lifecycle's answer goes first, so nothing starts a spawn on a closed
    // adapter. The closed adapter stays put: the level's final detaches still
    // reach the system that points at it, and a closed one touches nothing.
    GetEngine().Participants().ProvideBody = {};
    if (Bodies.has_value())
        Bodies->Close();
    if (SessionState.has_value())
        SessionState->Close();
    SessionState.reset();
}

// This game's data vocabulary, registered into whichever registries are asking:
// the engine's content stack at startup, and the data editor's.
void FpsGame::OnRegisterDataAssetTypes(DataAssetTypeRegistry& types,
                                            DataSchemaRegistry& schemas)
{
    RegisterFpsDataTypes(types, schemas);
}

void FpsGame::OnUnregisterDataAssetTypes(DataAssetTypeRegistry& types,
                                              DataSchemaRegistry& schemas)
{
    UnregisterFpsDataTypes(types, schemas);
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static FpsGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
