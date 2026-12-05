#include <navigation/NavAgentRegistration.h>

#include "NavAgentConsole.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <navigation/NavTraversal.h>
#include <world/RuntimeWorld.h>

#include <cassert>
#include <optional>

void RegisterNavigationAgents(EngineSchedule& schedule, RuntimeWorld& runtime, JobSystem* jobs,
                              const DataAssetCache* dataAssets, ConsoleRegistry* console)
{
    assert(schedule.Get<FreeLocomotionSystem>() != nullptr
           && "RegisterNavigationAgents needs RegisterMovementSystems first");
    schedule.Register<NavAgentSystem>(NavAgentSystem::Services{ runtime, jobs, dataAssets, console });
    // The engine emits world-link navigation links itself, and walking into the
    // aperture is the only way across them; an agent still plans through one only
    // when it holds the kind.
    World& world = runtime.Entities();
    if (GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
        if (const std::optional<GameplayTagId> kind = tags->RegisterTag(kNavWorldLinkTraversal))
            (void)RegisterNavTraversal(world, *kind, kNavCrossThroughLink);
    OrderMovementAfterInput<NavAgentSystem>(schedule);
    if (console != nullptr)
        RegisterNavigationAgentConsole(*console, runtime.Entities());
}
