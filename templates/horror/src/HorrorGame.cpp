#include "HorrorGame.h"

#include "TankSteeringSystem.h"

#include <abilities/AbilityKit.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <movement/MovementRegistration.h>
#include <participant/ParticipantLifecycle.h>
#include <pawn/AuthoredCameraSystem.h>
#include <pawn/PawnKit.h>
#include <physics/PhysicsRegistration.h>
#include <world/RuntimeWorld.h>

#include <cstdio>

void HorrorGame::OnConfigure(GameConfigureContext& ctx)
{
    // The name is the game's identity to the host -- its window, its saved
    // settings' namespace -- so it is the game's to state, not the host's to
    // guess.
    ctx.Config.App.Name = "Sencha Horror Template";
}

void HorrorGame::OnRegisterVocabulary(World& world)
{
    InstallPawnVocabulary(world);
}

void HorrorGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();
    Session = &engine.Services().Add<HorrorSessionPolicy>(engine, engine.Logging().GetLogger<HorrorGame>());
    Session->Open();

    // Where a player's body comes from: the pawn kit spawns data/pawn.sdata's
    // prefab at the level's start once the level has arrived.
    Pawns = &AddPawnKit(engine);

    // A dedicated host has nobody at a keyboard, so it is told how to serve
    // rather than how to play.
    std::printf("Sencha survival horror template\n");
    std::printf("  Load a map: +map levels/horror_room\n");
    std::printf("  W/S: walk | A/D: turn\n");
}

void HorrorGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPhysics(ctx.Schedule);

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session->Assets().DataAssets,
                            &GetEngine().Logging());
    ctx.Schedule.Register<TankSteeringSystem>();

    // The body lands and is looked at.
    RegisterPawnSystems(ctx.Schedule, *Pawns);
    AuthoredCameraSystem& camera = ctx.Schedule.Register<AuthoredCameraSystem>();
    camera.Owner = &GetEngine();
    camera.Log = &GetEngine().Logging().GetLogger<HorrorGame>();
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static HorrorGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
