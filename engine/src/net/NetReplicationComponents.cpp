#include <net/NetReplicationComponents.h>

#include <ecs/World.h>

bool IsReplicated(const World& world, EntityId entity) { return world.HasComponent<NetReplicated>(entity); }

void MarkReplicated(World& world, EntityId entity)
{
    if (world.IsRegistered<NetReplicated>() && world.IsAlive(entity) && !IsReplicated(world, entity))
        world.AddComponent<NetReplicated>(entity);
}
