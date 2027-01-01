#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <physics/LocalCollisionSets.h>
#include <world/relocation/Relocation.h>
#include <zone/CrossingRefusal.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>
#include <zone/ZoneParticipation.h>

#include <cstdint>
#include <optional>
#include <span>

class World;
struct GravityFrame;
struct ResolvedLink;
struct ResolvedLinkEnd;
struct ZoneCrossingRow;

// One end of a dock or a link as an entity entering it meets it.
struct CrossingEnd
{
    // Invalid for a dock.
    LinkId Link{};
    DockSide Entered = DockSide::A;
    std::uint32_t Directions = 0;
    // False when the edge turns a traveller about more than world up; a dock never does.
    bool Upright = true;
    ZoneId ExitZone{};
    // Empty while the zone past the end is not resident.
    std::optional<StoragePartitionId> ExitPartition{};
    ZoneParticipation ExitParticipation{};
};

[[nodiscard]] CrossingEnd CrossingEndOf(const ResolvedLinkEnd& entered);

struct CrossingAdmission
{
    CrossingRefusal Refusal = CrossingRefusal::None;
    // The zone the entity is moved into once it has crossed, by whoever owns the RuntimeWorld.
    std::optional<ZoneId> Transfer{};
};

// What the link and the entity's own data decide, which the authority and every client
// answer alike; None where only the far zone's residency or participation could refuse.
[[nodiscard]] CrossingRefusal CrossingRefusalEverywhere(const World& world, EntityId entity,
                                                        const ZoneCrossingRow& row, const CrossingEnd& entered);
// The same, classifying `entity` by the World's ZoneRules, which must be installed.
[[nodiscard]] CrossingRefusal CrossingRefusalEverywhere(const World& world, EntityId entity,
                                                        const CrossingEnd& entered);

// Whether `entity`, classified as `row`, may cross `entered`, and where it is
// stored after: docs/zone/membership.md, "Who may cross". A transfer it names
// is one MoveEntitiesToZones will accept.
[[nodiscard]] CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const ZoneCrossingRow& row,
                                              const CrossingEnd& entered);
// The same, classifying `entity` by the World's ZoneRules, which must be installed.
[[nodiscard]] CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const CrossingEnd& entered);

// After `group` (a relocated root, then its descendants) crossed `entered`:
// records the exit zone when the group stays stored in another, else forgets it
// (zone/DisplacedEntities.h).
void RecordStandingZone(World& world, std::span<const EntityId> group, const CrossingEnd& entered,
                        const CrossingAdmission& admitted);

// What `link`, entered at `entered`, does to whatever goes through it: the link's mapping and, for a link that carries
// gravity, that the traveller's gravity goes along. A character on a link that preserves gravity must also be kept
// standing, which movement/LinkTraversal.cpp does.
[[nodiscard]] RigidRelocation RelocationThrough(const World& world, const ResolvedLink& link, DockSide entered);

// Which way something falls past `link`, entered at `entered`, when it fell by `before` until then. For what is no
// entity, such as a particle; an entity goes through RelocationThrough.
[[nodiscard]] GravityFrame GravityFramePast(const ResolvedLink& link, DockSide entered, const GravityFrame& before);
// The same past the opening `entered`: `before` itself where there is none, or its link is not active.
[[nodiscard]] GravityFrame GravityFramePast(const World& world, const std::optional<LocalCollisionKey>& entered,
                                            const GravityFrame& before);

// Every link crossing relocates through this, so none skips the records: the zone it
// stands in, and the exit of an end letting no traveller in (zone/RecentLinkExits.h).
// A zone change `admitted` names is the caller's; a refused relocation records nothing.
RelocationResult RelocateThroughLink(World& world, EntityId root, const RigidRelocation& relocation,
                                     const CrossingEnd& entered, const CrossingAdmission& admitted);
