#include "PlatformerGame.h"


#include <abilities/AbilityKit.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <movement/MovementRegistration.h>
#include <participant/ParticipantLifecycle.h>
#include <pawn/OrbitCameraSystem.h>
#include <pawn/OrbitSteeringSystem.h>
#include <pawn/PawnKit.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <cstdio>

void PlatformerGame::OnConfigure(GameConfigureContext& ctx)
{
    // The name is the game's identity to the host -- its window, its saved
    // settings' namespace -- so it is the game's to state, not the host's to
    // guess.
    ctx.Config.App.Name = "Sencha Platformer Template";
}

void PlatformerGame::OnRegisterVocabulary(World& world)
{
    InstallPawnVocabulary(world);
}

void PlatformerGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();

    // Gameplay owns the mouse while it is being played. A standing request,
    // stated once: the shell releases the pointer while a menu is up and takes
    // it back on resume, and the platform layer drops it on focus loss, so
    // nothing here has to notice any of that happening.
    engine.SetPointerCaptured(true);

    Session = &engine.Services().Add<PlatformerSessionPolicy>(engine, engine.Logging().GetLogger<PlatformerGame>());
    Session->Open();

    // Where a player's body comes from: the pawn kit spawns data/pawn.sdata's
    // prefab at the level's start once the level has arrived.
    Pawns = &AddPawnKit(engine);

    // A dedicated host has nobody at a keyboard, so it is told how to serve
    // rather than how to play.
    std::printf("Sencha platformer template\n");
    std::printf("  Load a map: +map levels/platformer_room\n");
    std::printf("  Right mouse: orbit | WASD: move | Space: jump\n");
}

void PlatformerGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPhysics(ctx.Schedule);

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session->Assets().DataAssets,
                            &GetEngine().Logging());
    RegisterOrbitSteering(ctx.Schedule, GetEngine().Logging().GetLogger<PlatformerGame>());

    // The body lands and is looked at.
    RegisterPawnSystems(ctx.Schedule, *Pawns);
    RegisterOrbitCamera(ctx.Schedule, GetEngine().Logging().GetLogger<PlatformerGame>());
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static PlatformerGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
