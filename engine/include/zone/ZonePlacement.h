#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>

#include <functional>
#include <optional>

class World;

// World resource LoadedLevel installs.
struct ZonePlacement
{
    std::function<std::optional<StoragePartitionId>(const Vec3d&)> PartitionAt;
    std::function<std::optional<StoragePartitionId>(EntityId)> PartitionOfFocusFollowing;
};

[[nodiscard]] std::optional<StoragePartitionId> SpawnPartition(const World& world, EntityId spawner, const Vec3d& at);
