#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/CrossingRefusal.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>
#include <zone/ZoneParticipation.h>

#include <cstdint>
#include <optional>

class RuntimeWorld;
class World;
struct DockEndpoint;
struct FrameZoneView;
struct ResolvedLinkEnd;
struct RigidRelocation;
struct ZoneCrossingRow;

// One end of a dock or a link as an entity entering it meets it.
struct CrossingEnd
{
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
// A dock end, the zone past it as `zones` holds it this frame.
[[nodiscard]] CrossingEnd CrossingEndOf(const RuntimeWorld& runtime, const FrameZoneView& zones,
                                        const DockEndpoint& entered);

struct CrossingAdmission
{
    CrossingRefusal Refusal = CrossingRefusal::None;
    // The zone MoveEntitiesToZones moves the entity into once it has crossed.
    std::optional<ZoneId> Transfer{};
};

// Whether `entity`, classified as `row`, may cross `entered`, and where it is
// stored after: docs/zone/membership.md, "Who may cross".
[[nodiscard]] CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const ZoneCrossingRow& row,
                                              const CrossingEnd& entered);
// The same, classifying `entity` by the World's ZoneRules.
[[nodiscard]] CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const CrossingEnd& entered);

// Relocates `entity` through the edge it was admitted at, then, on the
// authority, moves it into the zone the admission names. False when the
// relocation refused, having changed nothing, or the transfer after it did.
[[nodiscard]] bool CommitCrossing(World& world, EntityId entity, const CrossingAdmission& admitted,
                                  const RigidRelocation& relocation);
