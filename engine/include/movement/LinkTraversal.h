#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>
#include <movement/components/LinkCrossing.h>
#include <world/ZoneTransfer.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class CharacterMoverPool;
class PhysicsWorld;
class World;
struct ApertureFrame;
struct LocalCollisionKey;
struct CharacterController;

// Character traversal through world links: docs/zone/links.md, "Character traversal".

// Whether the character's capsule, less ApertureTolerance::CapsuleRoom, meets no
// solid body but its own standing at `centre`, with `staticCollision` for the
// static geometry there.
[[nodiscard]] bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const Vec3d& centre, StaticCollisionSource staticCollision);

// The static geometry at one aperture of a link: its local collision set, the
// level's where the movers have no sets, and none while its sets are not built.
[[nodiscard]] std::optional<StaticCollisionSource> StaticCollisionAt(const CharacterMoverPool* movers, LinkId link,
                                                                     DockSide side);

// The nearest pose in front of the aperture's plane where the capsule has room against
// `around`: straight out from `centre`, or pulled inside the rectangle it fits. Null physics
// has room everywhere.
[[nodiscard]] std::optional<Vec3d> NearestRoomInFront(const PhysicsWorld* physics, EntityId entity,
                                                      const CharacterController& shape, const ApertureFrame& frame,
                                                      const Vec3d& centre, StaticCollisionSource around);

// The nearest pose standing beside an aperture in a floor that the capsule reaches from over
// the opening without meeting anything: clear of the opening, or with no room there, at its edge.
[[nodiscard]] std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity,
                                                    const CharacterController& shape, const ApertureFrame& frame,
                                                    const Vec3d& up, const Vec3d& centre,
                                                    StaticCollisionSource around);

// Whether the aperture refuses the character on every machine alike, so its floor stays
// closed: the answer CharacterMoverPool::SetApertureClosedTo takes.
[[nodiscard]] bool ApertureClosedTo(const World& world, EntityId character, LocalCollisionKey aperture);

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
