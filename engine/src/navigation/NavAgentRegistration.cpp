#include <navigation/NavAgentRegistration.h>

#include "NavAgentConsole.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <navigation/NavTraversal.h>
#include <world/RuntimeWorld.h>

#include <cassert>
#include <optional>

void InstallNavigationVocabulary(World& world)
{
    // The engine emits world-link navigation links, and walking through is the only
    // way across; an agent still needs the kind to plan through one.
    const std::optional<GameplayTagId> kind =
        world.EnsureResource<GameplayTagRegistry>().RegisterTag(kNavWorldLinkTraversal);
    assert(kind.has_value() && "the world-link traversal kind is a valid tag name");
    if (kind)
        (void)RegisterNavTraversal(world, *kind, kNavCrossThroughLink);
}

void RegisterNavigationAgents(EngineSchedule& schedule, RuntimeWorld& runtime, JobSystem* jobs,
                              const DataAssetCache* dataAssets, ConsoleRegistry* console)
{
    assert(schedule.Get<LocomotionSystem>() != nullptr
           && "RegisterNavigationAgents needs RegisterMovementSystems first");
    schedule.Register<NavAgentSystem>(NavAgentSystem::Services{ runtime, jobs, dataAssets, console });
    InstallNavigationVocabulary(runtime.Entities());
    SystemOrder order = schedule.OrderOf<NavAgentSystem>();
    OrderBeforeMovement(order);
    if (console != nullptr)
        RegisterNavigationAgentConsole(*console, runtime.Entities());
}
