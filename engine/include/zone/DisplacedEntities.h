#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Logger;
class RuntimeWorld;
class StoragePartitionSet;
class World;

// Group members at once, the default projectile capacity. A group past it is not
// recorded: docs/zone/membership.md, "Standing in another zone".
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

// A World resource: what stands in a zone other than the one storing it.
// docs/zone/membership.md, "Standing in another zone".
class DisplacedEntities
{
public:
    // `group` is a root and its descendants; replaces the root's record. All or
    // nothing: past kMaxDisplacedEntities it records none and counts a refusal.
    bool Note(const World& world, std::span<const EntityId> group, ZoneId zone, StoragePartitionId standsIn);
    void Forget(EntityId root);

    // Once a frame after residency processing; logs each end of a run of frames
    // with refusals.
    void Prune(const RuntimeWorld& runtime, Logger* log = nullptr);

    // The entities stored outside `partitions` that stand in a zone one of them stores.
    void CollectStandingIn(const World& world, const StoragePartitionSet& partitions,
                           std::vector<EntityId>& out) const;

    [[nodiscard]] std::span<const DisplacedEntity> Entries() const { return Entries_; }
    [[nodiscard]] std::uint64_t Refused() const { return Refused_; }

private:
    std::vector<DisplacedEntity> Entries_;
    std::uint64_t Refused_ = 0;
    RepeatedFailureLog Overload;
    bool OverloadOpened = false;
};

// None when the World has no DisplacedEntities.
void CollectDisplacedInto(const World& world, const StoragePartitionSet& partitions, std::vector<EntityId>& out);
