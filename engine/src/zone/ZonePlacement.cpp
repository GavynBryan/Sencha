#include <zone/ZonePlacement.h>

#include <ecs/World.h>
#include <world/RuntimeWorld.h>

std::optional<StoragePartitionId> ZonePartitionOf(const World& world, EntityId entity, const Vec3d& at)
{
    const bool alive = entity.IsValid() && world.IsAlive(entity);
    if (alive && world.GetEntityPartition(entity) != PersistentStoragePartition)
        return world.GetEntityPartition(entity);
    const ZonePlacement* zones = world.TryGetResource<ZonePlacement>();
    if (zones == nullptr)
        return std::nullopt;
    if (alive && zones->PartitionOfFocusFollowing)
        if (const std::optional<StoragePartitionId> followed = zones->PartitionOfFocusFollowing(entity))
            return followed;
    return zones->PartitionAt ? zones->PartitionAt(at) : std::nullopt;
}
