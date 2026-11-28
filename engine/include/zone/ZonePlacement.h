#pragma once

#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <zone/ZoneDemand.h>

#include <functional>
#include <optional>

// World resource LoadedLevel installs; each answers nullopt where its zone is not resident.
struct ZonePlacement
{
    // The partition of LoadedLevel::ZoneAt.
    std::function<std::optional<StoragePartitionId>(const Vec3d&)> PartitionAt;
    // The partition of LoadedLevel::FocusZoneOf.
    std::function<std::optional<StoragePartitionId>(FocusSourceId)> PartitionOf;
};
