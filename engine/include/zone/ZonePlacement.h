#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>

#include <functional>
#include <optional>

// World resource LoadedLevel installs; each answers nullopt where its zone is not resident.
struct ZonePlacement
{
    // The partition of LoadedLevel::ZoneAt.
    std::function<std::optional<StoragePartitionId>(const Vec3d&)> PartitionAt;
    // The partition of LoadedLevel::FocusZoneOf, for an entity in the persistent partition.
    std::function<std::optional<StoragePartitionId>(EntityId)> PartitionOf;
};
