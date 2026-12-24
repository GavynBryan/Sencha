#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <zone/FocusSourceId.h>

#include <functional>
#include <optional>
#include <vector>

class World;
class WorldPartitionRuntime;
struct ZoneHeader;

// World resource LoadedLevel installs.
struct ZonePlacement
{
    std::function<std::optional<StoragePartitionId>(const Vec3d&)> PartitionAt;
    std::function<std::optional<StoragePartitionId>(EntityId)> PartitionOfFocusFollowing;
    // Re-resolves the focus that follows `subject`, if one does, at a position
    // it was put at rather than walked to.
    std::function<void(EntityId subject, const Vec3d& position)> RelocateFocusFollowing;
    // The held focus source that follows `subject`, if one does.
    std::function<std::optional<FocusSourceId>(EntityId subject)> SourceFollowing;
    // Every entity a held focus source follows, replacing what `out` held.
    std::function<void(std::vector<EntityId>& out)> FocusSubjects;
    // What the manifest says of the zone held in a storage partition. Null in a scene level, and for the
    // persistent partition.
    std::function<const ZoneHeader*(StoragePartitionId)> ZoneHeldIn{};
    // The loaded world's partition, its manifest and the docks and links indexed
    // from it; null in a scene level.
    std::function<const WorldPartitionRuntime*()> Topology;
};

// Where `entity` is in the zone graph when it stands at `at`: its own zone
// partition, else the zone of the focus that follows it, else the zone whose
// bounds hold `at`. A spawn joins the zone of its spawner this way.
[[nodiscard]] std::optional<StoragePartitionId> ZonePartitionOf(const World& world, EntityId entity, const Vec3d& at);

// `entity` was put at `position` rather than moved there: the membership step's
// next sweep starts from it, so a placement is never swept as motion.
void ReseedZoneTraversal(World& world, EntityId entity, const Vec3d& position);
