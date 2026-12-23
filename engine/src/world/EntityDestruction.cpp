#include <world/EntityDestruction.h>

#include <ecs/World.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformHierarchy.h>

#include <algorithm>
#include <span>
#include <utility>

bool RequestEntityDestroy(World& world, EntityId entity)
{
    if (!IsSimulationAuthority(world) || !world.IsAlive(entity))
        return false;
    PendingEntityDestroys* pending = world.TryGetResource<PendingEntityDestroys>();
    if (pending == nullptr)
        pending = &world.AddResource<PendingEntityDestroys>();
    if (std::ranges::find(pending->Entities, entity) == pending->Entities.end())
        pending->Entities.push_back(entity);
    return true;
}

void DestroyRequestedEntities(World& world)
{
    PendingEntityDestroys* pending = world.TryGetResource<PendingEntityDestroys>();
    if (pending == nullptr || pending->Entities.empty())
        return;
    std::vector<EntityId> roots = std::exchange(pending->Entities, {});
    std::erase_if(roots, [&](EntityId root) { return !world.IsAlive(root); });
    for (const EntityId entity : RootAndDescendants(world, std::span<const EntityId>(roots)))
        if (world.IsAlive(entity))
            world.DestroyEntity(entity);
}

VerbAdmission EntityDestroyOperations::Destroy(EntityId entity)
{
    return RequestEntityDestroy(*Entities, entity) ? VerbAdmission::Accepted : VerbAdmission::Refused;
}
