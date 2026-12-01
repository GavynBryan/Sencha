#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionSet.h>
#include <math/Vec.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneRules.h>

#include <cstdint>
#include <memory>
#include <vector>

class Logger;
class World;
class WorldPartitionIndex;

// One tick of the membership step.
struct ZoneMembershipCounts
{
    std::uint32_t Candidates = 0;
    // Candidates that moved, so ran the dock sweep.
    std::uint32_t Swept = 0;
    std::uint32_t PlaneTests = 0;
    std::uint32_t Transfers = 0;
    std::uint32_t Placements = 0;
    // First seen with no seed. A dock crossed on that first moving tick is missed.
    std::uint32_t Unseeded = 0;
    std::uint32_t CapReached = 0;
};

// A World resource: where every crossing candidate stood at the last tick, and
// the step that sweeps them through docks (docs/zone/membership.md).
class ZoneTraversalTable
{
public:
    ZoneTraversalTable();
    ~ZoneTraversalTable();
    ZoneTraversalTable(ZoneTraversalTable&&) noexcept;
    ZoneTraversalTable& operator=(ZoneTraversalTable&&) noexcept;

    // Where an entity started this tick, from a creator that knows it (a
    // projectile's launch origin), so its first movement is swept.
    void Seed(EntityId entity, Vec3d position);
    // Where an entity was placed since the last tick; wins over where it stood.
    void Reseed(EntityId entity, Vec3d position);

    // Authority only, owner thread, outside any query, once per fixed tick after
    // the tick's movement. Candidates are roots in `zones`' Physics and Logic
    // partitions, the persistent partition excepted.
    void Advance(RuntimeWorld& runtime, const WorldPartitionIndex& index,
                 const FrameZoneView& zones, const Logger* log = nullptr);
    // In place of Advance on a tick the step does not run (no world manifest):
    // what was seeded or placed for that tick, and where candidates stood, are forgotten.
    void Idle();

    // Seeds and placements waiting for the next Advance.
    [[nodiscard]] std::size_t Pending() const { return Seeds.size() + Placed.size(); }
    [[nodiscard]] const ZoneMembershipCounts& LastTick() const { return Last; }
    [[nodiscard]] std::uint64_t CapReachedTotal() const { return CapReachedSum; }

private:
    struct Entry
    {
        EntityId Entity;
        Vec3d Position;
        DockId Suppressed;
    };
    struct Placement
    {
        EntityId Entity;
        Vec3d Position;
    };
    struct Queries;

    [[nodiscard]] const Entry* Find(const std::vector<Entry>& table, EntityId entity) const;

    std::unique_ptr<Queries> Cached;
    std::vector<Entry> Previous;
    std::vector<Entry> Current;
    std::vector<Entry> Seeds;
    std::vector<Entry> Placed;
    std::vector<ZoneTransfer> Transfers;
    std::vector<ZoneTransferOutcome> Outcomes;
    std::vector<Placement> Placements;
    std::vector<ZoneCrossingRow> Rows;
    std::vector<ZoneId> ResidentPhysics;
    StoragePartitionSet Swept;
    ZoneMembershipCounts Last;
    std::uint64_t CapReachedSum = 0;
    RepeatedFailureLog CapLog;
};

ZoneTraversalTable& EnsureZoneTraversalTable(World& world);
void SeedZoneTraversal(World& world, EntityId entity, Vec3d position);
