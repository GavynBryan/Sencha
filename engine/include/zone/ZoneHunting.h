#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateScope.h>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

class Logger;
class RuntimeWorld;
struct DockEndpoint;
class World;
class WorldPartitionRuntime;
struct ZoneResidencyChange;

struct ZoneHuntCounts
{
    std::uint32_t Started = 0;
    std::uint32_t Hops = 0;
    // Made live, or asked of the spawn service, in a resident zone it reached as a record.
    std::uint32_t Arrived = 0;
};

// A World resource: the hunts' clock and the two steps that start and move
// them (docs/zone/hunting.md). Authority only, owner thread.
class ZoneHuntTravel
{
public:
    // Before the detaching zones are captured, while their entities live: each
    // hunter in them starts hunting the focus subject the ZoneRules quarry
    // answer names, or goes on after the quarry of the hunt it was already on.
    void Start(RuntimeWorld& runtime, const WorldPartitionRuntime& partition,
               std::span<const ZoneResidencyChange> changes, const Logger* log = nullptr);

    // After residency processing, once a frame. Hunts advance by the simulated
    // time since the last call: `tick` ticks of `tickSeconds` each.
    void Advance(RuntimeWorld& runtime, const WorldPartitionRuntime& partition, std::uint64_t tick,
                 double tickSeconds, const Logger* log = nullptr);

    [[nodiscard]] const ZoneHuntCounts& Counts() const { return Total; }

private:
    struct Step;

    void AdvanceRecord(const Step& step, ZoneStateScope at, HuntingZoneEntry hunt, double elapsed);
    // A hunter made in a zone that does not think, taken on from dock to dock.
    void AdvanceLive(const Step& step, ZoneStateScope at, HuntingZoneEntry hunt, EntityId live, double elapsed);
    // False when the quarry is gone, which ends the hunt; `zone` is invalid while it is awaited.
    bool QuarryZone(const Step& step, ZoneStateScope at, const HuntingZoneEntry& hunt, ZoneId& zone);
    void Arrive(const Step& step, ZoneStateScope at, const HuntingZoneEntry& hunt, EntityId live);
    [[nodiscard]] Vec3d LandingBeyond(const Step& step, const DockEndpoint& dock, const HuntingZoneEntry& hunt,
                                      const Vec3d& fallback) const;

    std::optional<std::uint64_t> LastTick;
    std::vector<EntityId> Subjects;
    std::vector<ZoneId> Resident;
    std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>> Hunts;
    std::vector<PersistentEntityId> Party;
    ZoneHuntCounts Total;
};

ZoneHuntTravel& EnsureZoneHuntTravel(World& world);
