#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class Logger;
class RuntimeWorld;
class World;
class WorldPartitionRuntime;
struct ZoneResidencyChange;

struct ZoneHuntCounts
{
    std::uint32_t Started = 0;
    std::uint32_t Hops = 0;
    // Made live, or asked of the spawn service, in a resident zone it reached.
    std::uint32_t Arrived = 0;
};

// A World resource: the hunts' clock and the two steps that start and move
// them (docs/zone/hunting.md). Authority only, owner thread.
class ZoneHuntTravel
{
public:
    // Before the detaching zones are captured, while their entities live: each
    // hunter in them starts hunting the focus whose subject the ZoneRules
    // quarry answer names.
    void Start(RuntimeWorld& runtime, const WorldPartitionRuntime& partition,
               std::span<const ZoneResidencyChange> changes, const Logger* log = nullptr);

    // After residency processing, once a frame. Hunts advance by the simulated
    // time since the last call: `tick` ticks of `tickSeconds` each.
    void Advance(RuntimeWorld& runtime, const WorldPartitionRuntime& partition, std::uint64_t tick,
                 double tickSeconds, const Logger* log = nullptr);

    [[nodiscard]] const ZoneHuntCounts& Counts() const { return Total; }

private:
    std::optional<std::uint64_t> LastTick;
    std::vector<EntityId> Subjects;
    ZoneHuntCounts Total;
};

ZoneHuntTravel& EnsureZoneHuntTravel(World& world);
