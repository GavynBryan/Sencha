#include <net/NetReplicationComponents.h>

#include <ecs/World.h>

void MarkReplicated(World& world, EntityId entity)
{
    if (world.IsAlive(entity) && world.IsRegistered<NetReplicated>() && !world.HasComponent<NetReplicated>(entity))
        world.AddComponent<NetReplicated>(entity);
}
