#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <world/WorldGravity.h>

#include <optional>
#include <type_traits>

class World;

// Which way is down for an entity: docs/physics/rigid-bodies.md, "An entity's own gravity".
// Written by SetGravityFrame alone, and read through GravityOf.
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
    SENCHA_TOOLTIP("How far this entity's up is turned from the world's. It falls away from its own up.")
    Quatf Rotation = Quatf::Identity();
};

static_assert(std::is_trivially_copyable_v<GravityFrame>);

// Radians off a multiple of 45 degrees that a turn about a world axis is taken to be rounding:
// docs/physics/rigid-bodies.md, "A frame's rounding".
inline constexpr float kGravityFrameRounding = 1.0e-5f;

[[nodiscard]] constexpr bool FallsAsTheWorldDoes(const GravityFrame& frame)
{
    return frame.Rotation.X == 0.0f && frame.Rotation.Z == 0.0f;
}

// `rotation` as a frame stores it, equal bytes for equal frames; none for one that is zero or not finite.
[[nodiscard]] std::optional<Quatf> CanonicalGravityFrame(const Quatf& rotation);

// `world`, as something carrying `frame` falls: for a loop that already holds the column.
[[nodiscard]] Gravity GravityIn(const Gravity& world, const GravityFrame& frame);

// The world's own for an entity without a frame.
[[nodiscard]] Gravity GravityOf(const World& world, EntityId entity);

// False, changing nothing, when the entity carries no frame or `rotation` is none.
bool SetGravityFrame(World& world, EntityId entity, const Quatf& rotation);

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityFrame.sencha.h>
#endif
