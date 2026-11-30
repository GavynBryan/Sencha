#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct DockEndpoint;
class Logger;
class RuntimeWorld;
class World;
class WorldPartitionRuntime;
struct ZoneResidencyChange;

// Which of `subjects` the hunter remembers best; invalid for none.
using ZoneHuntQuarryFn = EntityId (*)(const World& world, EntityId hunter, std::span<const EntityId> subjects);

// A World resource. The module that keeps what a hunter knows registers how to
// read its quarry from it, so the zone layer reads no such state
// (docs/zone/hunting.md, "Starting").
class ZoneHuntQuarries
{
public:
    // Registering the same function again changes nothing.
    void Register(ZoneHuntQuarryFn quarry);
    // The first registered answer.
    [[nodiscard]] EntityId Of(const World& world, EntityId hunter, std::span<const EntityId> subjects) const;

private:
    std::vector<ZoneHuntQuarryFn> Quarries;
};

void InstallZoneHuntQuarry(World& world, ZoneHuntQuarryFn quarry);

// Where something arriving through `dock` stands on the floor of the resident zone beyond it; nullopt when
// that zone cannot say.
using ZoneLandingFn = std::optional<Vec3d> (*)(const RuntimeWorld& runtime, const DockEndpoint& dock);

// A World resource. The module that knows a zone's floor registers how to find
// it, so the zone layer reads no navigation (docs/zone/hunting.md, "Travelling").
class ZoneLandings
{
public:
    // Registering the same function again changes nothing.
    void Register(ZoneLandingFn landing);
    // The first registered answer.
    [[nodiscard]] std::optional<Vec3d> Of(const RuntimeWorld& runtime, const DockEndpoint& dock) const;

private:
    std::vector<ZoneLandingFn> Landings;
};

void InstallZoneLanding(World& world, ZoneLandingFn landing);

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
    // hunter in them that remembers a focus's subject starts hunting that focus.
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
