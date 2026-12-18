#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <movement/components/LinkCrossing.h>
#include <world/ZoneTransfer.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class World;

// What characters crossing links did, for the system that answers them
// (docs/zone/links.md, "What the world answers").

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
    // A replay left the character on another side of a link than its live ticks did.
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
    CrossingRefusal Refusal = CrossingRefusal::None;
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
    std::array<std::uint64_t, static_cast<std::size_t>(CrossingRefusal::Count)> Refusals{};
    // A commit whose carried remainder reached a second aperture; one hop a tick.
    std::uint64_t DeferredSecondCrossings = 0;
    std::uint64_t CentresBehind = 0;
    std::uint64_t ForcedTeardownResolutions = 0;
    std::uint64_t LeaseAcquisitions = 0;
    std::uint64_t LeaseReleases = 0;
    std::uint64_t LeasesLost = 0;
    // Characters moved out in front of an aperture after standing behind its plane in the rim band.
    std::uint64_t Rescues = 0;
    // Characters a floor's opening would not carry, put back on its rim.
    std::uint64_t PutOnRim = 0;
    std::uint64_t ReplayedEvents = 0;
    // A reconcile's focus left where it was: the pawn's position named more than one zone.
    std::uint64_t AmbiguousFocusAfterReplay = 0;
};

// A World resource: crossings since the last drain, one event per transition, and
// running totals. docs/zone/links.md, "What the world answers", for its bound.
struct LinkCrossings
{
    std::vector<LinkCrossingEvent> Events;
    // The zone changes the authority's crossings admitted, for the system that owns the RuntimeWorld to make.
    std::vector<ZoneTransfer> Transfers;
    LinkTraversalStats Stats;
    LinkCrossingOrigin Recording = LinkCrossingOrigin::Live;

    // Counts what has no event of its own; a replay repeats what was counted live.
    void CountLive(std::uint64_t LinkTraversalStats::* counter)
    {
        if (Recording == LinkCrossingOrigin::Live)
            ++(Stats.*counter);
    }
};

LinkCrossings& EnsureLinkCrossings(World& world);

// Adds the event and counts it: a replay's by itself, since its machine counted what it repeats.
void RecordLinkCrossing(LinkCrossings& log, LinkCrossingEvent event);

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
