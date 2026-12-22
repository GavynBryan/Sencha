#include "FpsSessionPolicy.h"

#include <app/Engine.h>
#include <components/ActiveCameraService.h>
#include <controller/ControllerRegistration.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <input/InputRegistration.h>
#include <movement/MovementRegistration.h>
#include <pawn/MovementInputBinding.h>
#include <physics/PhysicsRegistration.h>
#include <world/RuntimeWorld.h>

#ifdef SENCHA_ENABLE_DEBUG_UI
#include <debug/MovementStatePanel.h>
#endif

#include <cassert>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kAuthoredRoot = "assets";
constexpr std::string_view kInputProfilePath =
    "asset://data/input_default.sdata";
} // namespace

FpsSessionPolicy::FpsSessionPolicy(Engine& engine, Logger& log)
    : Host(engine)
    , Log(log)
{
}

FpsSessionPolicy::~FpsSessionPolicy() = default;

void FpsSessionPolicy::Open()
{
    Engine& engine = Host;
    RuntimeAssets& runtimeAssets = Assets();

    // Which gameplay features exist in this game's world. The engine's schema
    // registry carries the vocabulary for every component cooked content can
    // name; this decides which of them get storage here.
    World& world = engine.World().Entities();
    RegisterPhysicsComponents(world);
    RegisterMovement(world);
    RegisterControllerComponents(world);

    SetupInputMapping();

#ifdef SENCHA_ENABLE_DEBUG_UI
    // The other half of the movement tuning loop: the editor predicts what a
    // profile does, this reports what the running game resolved from it.
    // Composed here rather than by the engine overlay because the world being
    // simulated is the game's.
    engine.AddDebugPanel(std::make_unique<MovementStatePanel>(
        world, &runtimeAssets.DataAssets));
#endif
}

void FpsSessionPolicy::Close()
{
    World& world = Host.World().Entities();

    // Presentation policy: what this game was looking through stops being the
    // view before the level it was looking at goes.
    world.GetResource<ActiveCameraService>().SetActive(EntityId{});

    // Same rule the engine's content teardown follows, for the things this game
    // holds: the context lease and every data-asset handle go here, while their
    // owners still exist. The game object is a module-static whose destructor
    // runs at dlclose, long after the world that owns the context set.
    Input.Reset();
}

RuntimeAssets& FpsSessionPolicy::Assets()
{
    return Host.Content().Assets();
}

// Binds the game's controls. The action set loads first: a profile names its
// actions, and binding cannot resolve those names until the set is resident.
void FpsSessionPolicy::SetupInputMapping()
{
    World& world = Host.World().Entities();
    Input = BindInputProfile(world, Assets(), kInputProfilePath, "gameplay", Log);
    if (!Input.Ready())
    {
        Log.Error("no controls; the game cannot be played");
        return;
    }

    world.SetResource(MovementInputBinding{ .Move = Input.Require("move", Log), .Jump = Input.Require("jump", Log) });
    world.SetResource(LookInputBinding{ .Look = Input.Require("look", Log) });
}
