#include "HorrorGame.h"

#include "FixedCameraSystem.h"
#include "PawnSpawn.h"
#include "TankSteeringSystem.h"

#include <abilities/AbilityKit.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <app/GeneratedRegistration.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <movement/MovementRegistration.h>
#include <participant/ParticipantLifecycle.h>
#include <participant_spawn/ParticipantBodySpawns.h>
#include <physics/PhysicsRegistration.h>
#include <world/RuntimeWorld.h>

#include <cstdio>

HorrorSessionPolicy& HorrorGame::Session()
{
    return *GetEngine().Services().Get<HorrorSessionPolicy>();
}

void HorrorGame::OnConfigure(GameConfigureContext& ctx)
{
    // The name is the game's identity to the host -- its window, its saved
    // settings' namespace -- so it is the game's to state, not the host's to
    // guess.
    ctx.Config.App.Name = "Sencha Horror Template";
}

void HorrorGame::OnRegisterComponents(ComponentRegistrar& registrar)
{
    RegisterGeneratedComponents(registrar);
}

void HorrorGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();
    engine.Services().Add<HorrorSessionPolicy>(engine, engine.Logging().GetLogger<HorrorGame>()).Open();

    // What a participant is in this game, and where its body comes from. The
    // engine runs the lifecycle -- admit, compose, ask for a body, bind it,
    // reap on departure -- and holds a prefab request until its body lands and
    // is assigned. What only this game can answer is which prefab and where it
    // stands.
    Logger& log = engine.Logging().GetLogger<HorrorGame>();
    // After the session, whose settings these callbacks read, so it closes first.
    ParticipantBodySpawns& bodies = engine.Services().Add<ParticipantBodySpawns>(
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
        [&bodies](World&, EntityId participant) {
            bodies.StartSpawn(participant);
            return EntityId{};
        };

    // A dedicated host has nobody at a keyboard, so it is told how to serve
    // rather than how to play.
    std::printf("Sencha survival horror template\n");
    std::printf("  Load a map: +map levels/horror_room\n");
    std::printf("  W/S: walk | A/D: turn\n");
}

void HorrorGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPhysics(ctx.Schedule);
    // After physics, which owns the shape cache the loaded content's collision
    // goes into and the movers the streaming correction writes through.
    Session().RegisterSystems(ctx);

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session().Assets().DataAssets,
                            &GetEngine().Logging());
    ctx.Schedule.Register<TankSteeringSystem>();

    // Waits on content with no session, and on the authority with one: either
    // way its first act each frame is to ask where this player's pawn comes
    // from.
    {
        Logger& log = GetEngine().Logging().GetLogger<HorrorGame>();
        FixedCameraSystem& camera = ctx.Schedule.Register<FixedCameraSystem>();
        camera.Owner = &GetEngine();
        camera.Log = &GetEngine().Logging().GetLogger<HorrorGame>();
        SessionPlayerSystem& players = ctx.Schedule.Register<SessionPlayerSystem>();
        players.Owner = &GetEngine();
        players.Log = &log;

        // Settles pending scene spawns before the session presents bodies, so
        // a pawn that lands this frame is followed this frame.
        SpawnSettlementSystem& settlement =
            ctx.Schedule.Register<SpawnSettlementSystem>();
        settlement.Owner = &GetEngine();
        settlement.Log = &log;
        settlement.Bodies = GetEngine().Services().Get<ParticipantBodySpawns>();
    }
}

// This game's data vocabulary, registered into whichever registries are asking:
// the engine's content stack at startup, and the data editor's.
void HorrorGame::OnRegisterDataAssetTypes(DataAssetTypeRegistry& types,
                                            DataSchemaRegistry& schemas)
{
    RegisterHorrorDataTypes(types, schemas);
}

void HorrorGame::OnUnregisterDataAssetTypes(DataAssetTypeRegistry& types,
                                              DataSchemaRegistry& schemas)
{
    UnregisterHorrorDataTypes(types, schemas);
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static HorrorGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
