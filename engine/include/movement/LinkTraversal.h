#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <movement/components/LinkCrossing.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class CharacterMoverPool;
class World;

// Character traversal through world links: docs/zone/links.md, "Character traversal".

enum class LinkCrossingRefusal : std::uint8_t
{
    None,
    // The link's other zone is not resident.
    DestinationNotResident,
    NotUpright,
    // The link does not carry travellers in from this aperture.
    Direction,
    DestinationNoPhysics,
    // A zone-owned character's logic would stop in the zone it enters.
    DestinationNoLogic,
    // Nothing records an authored entity leaving its zone yet.
    AuthoredZoneOwned,
    // Back through the exit before the capsule cleared it.
    ReverseBeforeClear,
    // The relocation itself refused a member of the character's group.
    RelocationRefused,
    Count,
};

[[nodiscard]] const char* LinkCrossingRefusalName(LinkCrossingRefusal refusal);

// How a capsule stands against the aperture a crossing is judged at.
enum class CrossingContact : std::uint8_t
{
    Apart,
    Touching,
    // The swept centre went through the rectangle the capsule fits, front to back.
    CentrePassed,
};

enum class CrossingAction : std::uint8_t
{
    None,
    Commit,
    // Keep the centre in front of the plane.
    Hold,
};

struct CrossingStep
{
    CrossingPhase Next = CrossingPhase::Clear;
    CrossingAction Action = CrossingAction::None;
};

// Every phase transition. `traversable` is asked only of a passed centre.
[[nodiscard]] CrossingStep StepCrossingPhase(CrossingPhase phase, CrossingContact contact, bool traversable);

enum class LinkCrossingEventKind : std::uint8_t
{
    OverlapBegan,
    Committed,
    BackedOut,
    Cleared,
    Held,
    // The link stopped resolving while the character was crossing it.
    Abandoned,
};

struct LinkCrossingEvent
{
    LinkCrossingEventKind Kind = LinkCrossingEventKind::OverlapBegan;
    EntityId Entity{};
    LinkId Link{};
    DockSide Entered = DockSide::A;
    LinkCrossingRefusal Refusal = LinkCrossingRefusal::None;
    // For a commit: the zone entered, where the centre landed and its new serial.
    ZoneId Destination{};
    Vec3d Centre = Vec3d::Zero();
};

struct LinkTraversalStats
{
    std::uint64_t OverlapStarts = 0;
    std::uint64_t Commits = 0;
    std::uint64_t BackOuts = 0;
    std::uint64_t Cleared = 0;
    std::uint64_t Abandoned = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(LinkCrossingRefusal::Count)> Refusals{};
    // A commit whose carried remainder entered a second aperture; one hop a tick.
    std::uint64_t DeferredSecondCrossings = 0;
    std::uint64_t ForcedTeardownResolutions = 0;
    std::uint64_t LeaseAcquisitions = 0;
    std::uint64_t LeaseReleases = 0;
    std::uint64_t LeasesLost = 0;
    std::uint64_t RecessTooShallow = 0;
};

// A World resource: what crossings did since its holder last drained it, and
// running totals. One event per transition, so it is bounded by the characters
// swept between drains; the engine drains it every tick, and a host stepping
// characters by hand drains it itself.
struct LinkCrossings
{
    std::vector<LinkCrossingEvent> Events;
    LinkTraversalStats Stats;
};

LinkCrossings& EnsureLinkCrossings(World& world);

// The part of a tick between two sweeps, so a commit's tick fraction is where in
// the whole tick it happened.
struct SweepSpan
{
    float Begin = 0.0f;
    float End = 1.0f;
};

// Judges one sweep of a character's capsule centre from `from` to `to` against
// the resolved links, and commits, holds or clears its crossing. Owner thread,
// outside any query: a commit relocates and may move partitions. With no link
// resolved and no crossing in progress it reads one resource and returns.
void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span = {});
