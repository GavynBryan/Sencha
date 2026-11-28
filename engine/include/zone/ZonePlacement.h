#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>

#include <functional>
#include <optional>

class World;

// World resource LoadedLevel installs; each answers nullopt where its zone is not resident.
struct ZonePlacement
{
    // The partition of LoadedLevel::ZoneAt.
    std::function<std::optional<StoragePartitionId>(const Vec3d&)> PartitionAt;
    // The partition of the zone the streaming focus following an entity stands in.
    std::function<std::optional<StoragePartitionId>(EntityId)> PartitionFollowing;
};

// The zone partition a run-time entity made by `spawner` at `at` joins; nullopt when no zone answers:
// docs/gameplay/inventory.md, "Where a drop lands".
[[nodiscard]] std::optional<StoragePartitionId> SpawnPartition(const World& world, EntityId spawner, const Vec3d& at);
