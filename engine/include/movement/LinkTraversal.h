#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>
#include <movement/components/LinkCrossing.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>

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
