#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <world/GravityFrameChanges.h>
#include <world/WorldGravity.h>

#include <optional>
#include <type_traits>

class World;

// Which way is down for an entity: docs/physics/rigid-bodies.md, "An entity's own gravity". CharacterMovement
// brings one and nothing else does. SetGravityFrame makes every value; replication, a correction and loading put
// back what it made.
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
    SENCHA_TOOLTIP("How far this character's up is turned from the world's. It falls, stands and walks that way; "
                   "its view does not turn yet.")
    Quatf Rotation = Quatf::Identity();
};

static_assert(std::is_trivially_copyable_v<GravityFrame>);

// What a stored frame takes for rounding (docs/physics/rigid-bodies.md, "A frame's rounding"). A link has its
// own tolerance for keeping world up; these decide the bytes of saved frames, so retuning links leaves them.
// One less the cosine between up and a world axis: 0.26 degrees.
inline constexpr float kFrameTiltSnapCosine = 1.0e-5f;
// Off a multiple of 45 degrees about that axis: 0.0006 degrees.
inline constexpr float kFrameTurnSnapRadians = 1.0e-5f;

// Asks only about up: someone back on the floor may keep a turn about it. Exact, because an up near the
// world's is stored as the world's.
[[nodiscard]] constexpr bool FallsAsTheWorldDoes(const GravityFrame& frame)
{
    return frame.Rotation.X == 0.0f && frame.Rotation.Z == 0.0f;
}

// True for an entity without a frame.
[[nodiscard]] bool FallsAsTheWorldDoes(const World& world, EntityId entity);

// What == is not: -0 and +0 are equal and are other bytes in a save, a snapshot and a hash.
[[nodiscard]] bool SameFrameBytes(const GravityFrame& a, const GravityFrame& b);

// `rotation` as a frame stores it, equal bytes for equal frames. None for one that is not finite, or whose
// squared length is too small for a float (a length under 1e-19) or too large for one (over 1e19).
[[nodiscard]] std::optional<Quatf> CanonicalGravityFrame(const Quatf& rotation);

// Which to ask. WorldGravityOf(world): something with no way down of its own, such as water or a room.
// GravityOf(world, entity): anything that falls or stands. GravityIn: the same, in a loop that already
// holds the world's answer and each entity's frame.
[[nodiscard]] Gravity GravityOf(const World& world, EntityId entity);
[[nodiscard]] Gravity GravityIn(const Gravity& worldGravity, const GravityFrame& frame);

// The entity's up: exactly the world's where it falls as the world does.
[[nodiscard]] Vec3d UpOf(const GravityFrame& frame);

// The turn itself, at length one whatever the frame holds, and the identity for zero. Nothing outside
// GravityFrame.cpp reads `Rotation` to turn by, since a hostile authority may have sent one of any length.
[[nodiscard]] Quatf UnitRotationOf(const GravityFrame& frame);

// Turns it and, where that changes what is stored, keeps `cause` for LastGravityFrameChange. False, changing
// nothing, when the entity carries no frame or `rotation` is none.
bool SetGravityFrame(World& world, EntityId entity, const Quatf& rotation, const GravityFrameCause& cause);

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityFrame.sencha.h>
#endif
