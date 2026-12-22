#include "FpsGame.h"

#include <abilities/AbilityKit.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/GameModule.h>
#include <core/console/ConsoleService.h>
#include <controller/ControllerRegistration.h>
#include <controller/LocalLookFollowSystem.h>
#include <controller/LookIntegrationSystem.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputRegistration.h>
#include <inventory/InventoryKit.h>
#include <movement/MovementRegistration.h>
#include <navigation/NavAgentRegistration.h>
#include <participant/ParticipantLifecycle.h>
#include <pawn/FirstPersonCameraSystem.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnStreamingSystem.h>
#include <pawn/PawnSteeringSystem.h>
#include <save/SavedGames.h>
#include <perception/PerceptionRegistration.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <cstdio>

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
    InstallPawnVocabulary(world);
}

void FpsGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();

    // Gameplay owns the mouse while it is being played. A standing request,
    // stated once: the shell releases the pointer while a menu is up and takes
    // it back on resume, and the platform layer drops it on focus loss, so
    // nothing here has to notice any of that happening.
    engine.SetPointerCaptured(true);

    Session = &engine.Services().Add<FpsSessionPolicy>(engine, engine.Logging().GetLogger<FpsGame>());
    Session->Open();
    engine.Saves().KeepLevelState();

    // Where a player's body comes from: the pawn kit spawns data/pawn.sdata's
    // prefab at the level's start once the level has arrived.
    Pawns = &AddPawnKit(engine);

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
    // After physics, which owns the movers the streaming correction writes through.
    ctx.Schedule.Register<PawnStreamingSystem>().Owner = &GetEngine();

    // Movement stands on the ability kit, which the engine registers for every
    // host before this hook: a pawn's move speed is an attribute the kit
    // resolves each tick.
    RegisterMovementSystems(ctx.Schedule, Session->Assets().DataAssets,
                            &GetEngine().Logging());
    RegisterControllerSystems(ctx.Schedule);
    RegisterInventorySystems(ctx.Schedule);
    RegisterPawnSteering(ctx.Schedule, GetEngine().Logging().GetLogger<FpsGame>());

    // Anything placed with a Nav Agent walks where it is sent (nav.agent.goto);
    // the player's own pawn is steered by input instead.
    RegisterNavigationAgents(ctx.Schedule, GetEngine().World(), &GetEngine().Jobs(),
                             &Session->Assets().DataAssets, &GetEngine().Console().Registry());

    // The body lands, takes this machine's look, and is looked through.
    RegisterPawnSystems(ctx.Schedule, *Pawns);
    ctx.Schedule.Register<LocalLookFollowSystem>();
    RegisterFirstPersonCamera(ctx.Schedule, GetEngine().Logging().GetLogger<FpsGame>());
}

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static FpsGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
