#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/ZoneId.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Logger;
class RuntimeWorld;
class StoragePartitionSet;
class World;

// Members of recorded groups at once, counting each member of a group once. A
// group past it is not recorded: docs/zone/membership.md, "Standing in another zone".
inline constexpr std::size_t kMaxDisplacedEntities = 256;

// One member of a group stored in one zone's partition and standing in another zone's space.
struct DisplacedEntity
{
    EntityId Entity{};
    EntityId Root{};
    StoragePartitionId StoredIn{};
    ZoneId Zone{};
    StoragePartitionId StandsIn{};
};

// What the record changes in one view over a set of partitions.
class DisplacedInView
{
public:
    // Stored outside the view's partitions, standing in one of them: drawn in
    // addition to what the partitions store.
    std::vector<EntityId> Standing;

    void Clear();
    // Sorted, so IsStray is a search.
    void AddStray(EntityId entity, StoragePartitionId storedIn);
    // Drawn by neither the partitions' walk nor Standing; the caller draws it.
    void Withhold(EntityId entity, StoragePartitionId storedIn);
    void Seal();

    [[nodiscard]] bool IsStray(EntityId entity) const { return std::ranges::binary_search(Strays_, entity); }

    // Calls `row(i)` for each row of `chunk` the view draws: all of them unless
    // the chunk's partition stores a stray, which is the only per-row test.
    template <typename Chunk, typename Row>
    void ForEachRowDrawn(const Chunk& chunk, Row&& row) const
    {
        if (!std::ranges::binary_search(StrayPartitions_, chunk.Partition()))
        {
            for (std::uint32_t i = 0; i < chunk.Count(); ++i)
                row(i);
            return;
        }
        for (std::uint32_t i = 0; i < chunk.Count(); ++i)
            if (!IsStray(chunk.Entity(i)))
                row(i);
    }

private:
    std::vector<EntityId> Strays_;
    std::vector<StoragePartitionId> StrayPartitions_;
};

// A World resource: what stands in a zone other than the one storing it.
// docs/zone/membership.md, "Standing in another zone".
class DisplacedEntities
{
public:
    // `group` is a root and its descendants; replaces the root's record. All or
    // nothing: past kMaxDisplacedEntities it records none and counts a refusal.
    bool Record(const World& world, std::span<const EntityId> group, ZoneId zone, StoragePartitionId standsIn);
    void Forget(EntityId root);

    // Drops what died, moved storage or stands in a zone that no longer owns the
    // partition recorded. Residency processing runs it, so no reader sees a stale entry.
    void Prune(const RuntimeWorld& runtime);

    // Once a frame; logs each end of a run of frames with refusals.
    void ReportRefusals(Logger& log);

    void CollectFor(const World& world, const StoragePartitionSet& partitions, DisplacedInView& out) const;

    [[nodiscard]] std::span<const DisplacedEntity> Entries() const { return Entries_; }
    [[nodiscard]] std::uint64_t Refused() const { return Refused_; }

private:
    std::vector<DisplacedEntity> Entries_;
    std::uint64_t Refused_ = 0;
    RepeatedFailureLog Overload;
    bool OverloadOpened = false;
};

// Empty when the World has no DisplacedEntities.
void CollectDisplacedInto(const World& world, const StoragePartitionSet& partitions, DisplacedInView& out);
