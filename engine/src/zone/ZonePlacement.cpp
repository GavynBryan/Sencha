#include <zone/ZonePlacement.h>

#include <ecs/World.h>
#include <world/RuntimeWorld.h>

std::optional<StoragePartitionId> SpawnPartition(const World& world, EntityId spawner, const Vec3d& at)
{
    const bool spawned = spawner.IsValid() && world.IsAlive(spawner);
    if (spawned && world.GetEntityPartition(spawner) != PersistentStoragePartition)
        return world.GetEntityPartition(spawner);
    const ZonePlacement* zones = world.TryGetResource<ZonePlacement>();
    if (zones == nullptr)
        return std::nullopt;
    if (spawned && zones->PartitionOfFocusFollowing)
        if (const std::optional<StoragePartitionId> followed = zones->PartitionOfFocusFollowing(spawner))
            return followed;
    return zones->PartitionAt ? zones->PartitionAt(at) : std::nullopt;
}
