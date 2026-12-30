#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <world/GravityFrameChanges.h>
#include <world/WorldGravity.h>

#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>

class World;

// Which way is down for an entity: docs/physics/rigid-bodies.md, "An entity's own gravity". CharacterMovement brings
// one. InheritGravityFrame and EnsureGravityFrameForTilt give one to something else whose up is not the World's.
// SetGravityFrame makes every value; replication, a correction and loading put back what it made.
struct SENCHA_COMPONENT("sencha.gravity_frame")
       SENCHA_SCHEMA("GravityFrame")
       SENCHA_SCENE_CHUNK("GRVF")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
       SENCHA_SAVED
GravityFrame
{
    // Applied to world up, gives the entity's up.
    SENCHA_FIELD("rotation")
    SENCHA_LABEL("Gravity turn")
    SENCHA_TOOLTIP("How far this entity's up is turned from the world's. It falls that way, and a character stands, "
                   "walks and looks by it.")
    Quatf Rotation = Quatf::Identity();
};

static_assert(std::is_trivially_copyable_v<GravityFrame>);

// What a stored frame takes for rounding (docs/physics/rigid-bodies.md, "A frame's rounding"). These decide the bytes
// of saved frames.
// One less the cosine between up and a world axis: 0.25 degrees. A little under what a link may tilt someone by and
// still keep their up (kUprightCosineTolerance), as a body carried by a link turns with its snapped frame.
inline constexpr float kFrameTiltSnapCosine = 9.5e-6f;
// Off a multiple of 45 degrees about that axis: 0.0006 degrees.
inline constexpr float kFrameTurnSnapRadians = 1.0e-5f;

// Asks only about up: someone back on the floor may keep a turn about it. Exact, because an up near the
// world's is stored as the world's.
[[nodiscard]] constexpr bool FallsAsTheWorldDoes(const GravityFrame& frame)
{
    return frame.Rotation.X == 0.0f && frame.Rotation.Z == 0.0f;
}

// Asks about the whole turn, for what is measured in the frame: nothing in this one differs from the world.
[[nodiscard]] constexpr bool TurnsNothing(const GravityFrame& frame) { return frame.Rotation == Quatf::Identity(); }

// The frame an effect is given, on the machine that starts it and on every other. An effect goes by the up alone, so one
// that only turns about up is given as none.
[[nodiscard]] constexpr GravityFrame GravityFrameForEffect(const GravityFrame& frame)
{
    return FallsAsTheWorldDoes(frame) ? GravityFrame{} : frame;
}

// True for an entity without a frame.
[[nodiscard]] bool FallsAsTheWorldDoes(const World& world, EntityId entity);

// What == is not: -0 and +0 are equal and are other bytes in a save, a snapshot and a hash.
[[nodiscard]] inline bool SameFrameBytes(const GravityFrame& a, const GravityFrame& b)
{
    return std::memcmp(&a, &b, sizeof(GravityFrame)) == 0;
}

// `rotation` as a frame stores it, equal bytes for equal frames. None for one that is not finite, or whose
// squared length is too small for a float (a length under 1e-19) or too large for one (over 1e19).
[[nodiscard]] std::optional<Quatf> CanonicalGravityFrame(const Quatf& rotation);

// Which to ask. WorldGravityOf(world): something with no way down of its own, such as water or a room.
// GravityOf(world, entity): anything that falls or stands. GravityIn: the same, in a loop that already
// holds the world's answer and each entity's frame.
[[nodiscard]] Gravity GravityOf(const World& world, EntityId entity);
// Use UpOf.
[[nodiscard]] Vec3d TurnedUpOf(const GravityFrame& frame);
[[nodiscard]] inline Gravity GravityIn(const Gravity& worldGravity, const GravityFrame& frame)
{
    return FallsAsTheWorldDoes(frame) ? worldGravity
                                      : Gravity{ .Up = TurnedUpOf(frame), .Strength = worldGravity.Strength };
}

// The entity's up: exactly the world's where it falls as the world does.
[[nodiscard]] Vec3d UpOf(const World& world, EntityId entity);
[[nodiscard]] inline Vec3d UpOf(const GravityFrame& frame)
{
    return FallsAsTheWorldDoes(frame) ? Vec3d::Up() : TurnedUpOf(frame);
}

// As far apart, in radians, as rounding leaves one up worked out by way of different links.
inline constexpr float kFallAlikeRadians = 1.0e-5f;

// Compares only the up. Tighter than SameUp (math/geometry/3d/RigidMapping.h), which overlooks a real tilt of a quarter
// of a degree: two that fall alike here may be made to fall as one.
[[nodiscard]] inline bool FallAlike(const GravityFrame& a, const GravityFrame& b)
{
    return (UpOf(a) - UpOf(b)).SqrMagnitude() <= kFallAlikeRadians * kFallAlikeRadians;
}

// The turn itself, at length one whatever the frame holds, and the identity for zero. Nothing outside
// GravityFrame.cpp reads `Rotation` to turn by, since a hostile authority may have sent one of any length.
[[nodiscard]] Quatf UnitRotationOf(const GravityFrame& frame);

// One that turns nothing for an entity without a frame.
[[nodiscard]] GravityFrame GravityFrameOf(const World& world, EntityId entity);
// The frame `entity` falls by, whatever it hangs from: only a root carries one.
[[nodiscard]] GravityFrame GravityFrameOfRoot(const World& world, EntityId entity);
// The same in a loop over a chunk, whose `frames` are empty when its entities carry none.
[[nodiscard]] constexpr GravityFrame GravityFrameAt(std::span<const GravityFrame> frames, std::size_t row)
{
    return frames.empty() ? GravityFrame{} : frames[row];
}

// A look, a wish and a facing are measured in the entity's own axes, where its up is +Y. These take a direction or a
// rotation out of those axes and back. A frame that turns nothing gives back the same bits.
[[nodiscard]] Vec3d FrameToWorld(const GravityFrame& frame, const Vec3d& direction);
[[nodiscard]] Quatf FrameToWorld(const GravityFrame& frame, const Quatf& rotation);
[[nodiscard]] Vec3d WorldToFrame(const GravityFrame& frame, const Vec3d& direction);
[[nodiscard]] Quatf WorldToFrame(const GravityFrame& frame, const Quatf& rotation);

// `worldTurn`, which turns things in the world, as a turn of what is measured in the frame.
[[nodiscard]] Quatf TurnInFrame(const GravityFrame& frame, const Quatf& worldTurn);

// The frame of one whose gravity went through `worldTurn` with it, as SetGravityFrame stores it.
[[nodiscard]] GravityFrame CarriedGravityFrame(const GravityFrame& frame, const Quatf& worldTurn);
// The one that turns the World's up onto the unit `up` by the shortest way.
[[nodiscard]] GravityFrame GravityFrameWithUp(const Vec3d& up);

// The rotation in the world of a body that stands along its own up and faces `yaw`, and the yaw a body faces.
[[nodiscard]] Quatf StandingRotation(const GravityFrame& frame, float yaw);
[[nodiscard]] float StandingYaw(const GravityFrame& frame, const Quatf& rotation);

// Turns it and, where that changes what is stored, keeps `cause` for LastGravityFrameChange. False, changing
// nothing, when the entity carries no frame or `rotation` is none. The body is left as it lies: its caller turns it.
bool SetGravityFrame(World& world, EntityId entity, const Quatf& rotation, const GravityFrameCause& cause);

// Makes `entity`, which somebody has just launched, dropped or taken up, fall the way `frame` says. A frame it already
// has is overwritten. One without is given a frame only where `frame`'s up is not the World's, which changes the
// archetype.
void InheritGravityFrame(World& world, EntityId entity, const GravityFrame& frame);
// For an `entity` about to be turned by `worldTurn`: adds a frame that turns nothing yet, so that SetGravityFrame has
// one to turn. Does nothing where it has one already, where `worldTurn` leaves the World's up as it was, or in a World
// without the component. Changes the archetype.
void EnsureGravityFrameForTilt(World& world, EntityId entity, const Quatf& worldTurn);

// SetGravityFrame, and the body turned with it: it stands along the new up and faces as it did in its own axes. A
// child stays as its parent places it.
bool SetGravityAndTurnBody(World& world, EntityId entity, const Quatf& rotation, const GravityFrameCause& cause);

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityFrame.sencha.h>
#endif
