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
    // Re-resolves the focus that follows `subject`, if one does, at a position
    // it was put at rather than walked to.
    std::function<void(EntityId subject, const Vec3d& position)> RelocateFocusFollowing;
};

[[nodiscard]] std::optional<StoragePartitionId> SpawnPartition(const World& world, EntityId spawner, const Vec3d& at);
