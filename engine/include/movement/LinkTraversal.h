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

[[nodiscard]] const char* LinkCrossingRefusalName(LinkCrossingRefusal refusal);

// What one sweep, or what follows from it, shows of the aperture a crossing is judged at.
enum class CrossingInput : std::uint8_t
{
    Apart,
    Touching,
    // The swept centre went through the rectangle the capsule fits, front to back.
    CentrePassed,
    // The centre is behind the plane outside that rectangle: it came in through the rim band.
    CentreBehind,
    // The link no longer resolves at this aperture, or something else moved the character.
    LinkGone,
    Relocated,
    RelocationRefused,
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

// Every phase transition. `traversable` is asked only of a centre at or behind the plane.
// A commit leaves the phase as it was until the relocation's outcome is stepped.
[[nodiscard]] CrossingStep StepCrossingPhase(CrossingPhase phase, CrossingInput input, bool traversable);

// Ends a crossing, for a link that no longer resolves and a move from elsewhere.
void EndLinkCrossing(LinkCrossing& crossing);

enum class LinkCrossingEventKind : std::uint8_t
{
    OverlapBegan,
    Committed,
    BackedOut,
    Cleared,
    Held,
    // The link stopped resolving while the character was crossing it.
    Abandoned,
    // The centre went behind the plane through the rim band.
    CentreBehind,
    // A prediction replay left the character on the other side of a link from
    // where its live ticks had it.
    Reconciled,
};

// A replay re-derives crossings its machine already reported live.
enum class LinkCrossingOrigin : std::uint8_t
{
    Live,
    Replayed,
};

struct LinkCrossingEvent
{
    LinkCrossingEventKind Kind = LinkCrossingEventKind::OverlapBegan;
    EntityId Entity{};
    LinkId Link{};
    DockSide Entered = DockSide::A;
    LinkCrossingRefusal Refusal = LinkCrossingRefusal::None;
    // For a commit: the zone entered and where the centre landed.
    ZoneId Destination{};
    Vec3d Centre = Vec3d::Zero();
    LinkCrossingOrigin Origin = LinkCrossingOrigin::Live;
};

struct LinkTraversalStats
{
    std::uint64_t OverlapStarts = 0;
    std::uint64_t Commits = 0;
    std::uint64_t BackOuts = 0;
    std::uint64_t Cleared = 0;
    std::uint64_t Abandoned = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(LinkCrossingRefusal::Count)> Refusals{};
    // A commit whose carried remainder reached a second aperture; one hop a tick.
    std::uint64_t DeferredSecondCrossings = 0;
    std::uint64_t CentresBehind = 0;
    std::uint64_t ForcedTeardownResolutions = 0;
    std::uint64_t LeaseAcquisitions = 0;
    std::uint64_t LeaseReleases = 0;
    std::uint64_t LeasesLost = 0;
    std::uint64_t RecessTooShallow = 0;
    // Events a prediction replay recorded; none of them reaches the counters above.
    std::uint64_t ReplayedEvents = 0;
};

// A World resource: crossings since the last drain, one event per transition, and
// running totals. docs/zone/links.md, "What the world answers", for its bound.
struct LinkCrossings
{
    std::vector<LinkCrossingEvent> Events;
    LinkTraversalStats Stats;
    // What the events recorded now are; set only through LinkCrossingReplay.
    LinkCrossingOrigin Recording = LinkCrossingOrigin::Live;
};

LinkCrossings& EnsureLinkCrossings(World& world);

// Marks every crossing recorded while it lives as a replay's.
class LinkCrossingReplay
{
public:
    explicit LinkCrossingReplay(World& world);
    ~LinkCrossingReplay();
    LinkCrossingReplay(const LinkCrossingReplay&) = delete;
    LinkCrossingReplay& operator=(const LinkCrossingReplay&) = delete;

private:
    LinkCrossings* Log = nullptr;
    LinkCrossingOrigin Outer = LinkCrossingOrigin::Live;
};

// The part of a tick between two sweeps, so a commit's tick fraction is where in
// the whole tick it happened.
struct SweepSpan
{
    float Begin = 0.0f;
    float End = 1.0f;
};

// Judges one sweep of a character's capsule centre against the resolved links.
// Owner thread, outside any query: a commit relocates and may move partitions.
void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span = {});
