#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <cstddef>
#include <array>
#include <cstdint>

#include <core/metadata/EnumSchema.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Plane.h>

//=============================================================================
// Physics public vocabulary
//
// Engine-typed, backend-free. Nothing here names or includes Jolt; the Jolt
// instance lives behind PhysicsWorld's PIMPL (see src/physics/PhysicsWorldImpl.h).
// Gameplay and ECS code depend only on these types.
//=============================================================================

// How a body participates in the simulation.
//   Static    - never moves; world geometry. No mass, no integration.
//   Kinematic - moved by setting its transform; pushes dynamics, ignores them.
//   Dynamic   - integrated from forces, gravity, and contacts.
enum class BodyMotion : uint8_t
{
    Static = 0,
    Kinematic = 1,
    Dynamic = 2,
};

template <>
struct EnumSchema<BodyMotion>
{
    static constexpr std::array Values = {
        EnumValue{ BodyMotion::Static, "static", {}, "Never moves: world geometry." },
        EnumValue{ BodyMotion::Kinematic, "kinematic", {}, "Moved by setting its transform; pushes what is dynamic." },
        EnumValue{ BodyMotion::Dynamic, "dynamic", {}, "Falls, collides and is pushed." },
    };
};

// How a body meets what lies on its path through one step.
enum class BodyMotionQuality : uint8_t
{
    Discrete = 0,
    Swept = 1,
};

template <>
struct EnumSchema<BodyMotionQuality>
{
    static constexpr std::array Values = {
        EnumValue{ BodyMotionQuality::Discrete, "discrete", {}, "Tested where each step ends: a fast body can pass through a wall. For cheap debris." },
        EnumValue{ BodyMotionQuality::Swept, "swept", {}, "A dynamic body moving fast for its size is swept along each step, so it stops at a wall it would pass." },
    };
};

// Which machine of a session moves a dynamic body. Alone, a machine moves them all.
enum class BodySimulator : uint8_t
{
    Server = 0,
    EachMachine = 1,
};

template <>
struct EnumSchema<BodySimulator>
{
    static constexpr std::array Values = {
        EnumValue{ BodySimulator::Server, "server", {}, "Every player sees it in the same place, and it can block, be pushed and be carried." },
        EnumValue{ BodySimulator::EachMachine, "each_machine", "Each machine", "Debris: it meets the level and other debris alone, and lies in a different place for each player." },
    };
};

// What a body's surface gives a contact unless it is authored otherwise.
inline constexpr float kDefaultBodyFriction = 0.2f;
inline constexpr float kDefaultBodyRestitution = 0.0f;

// The most different surfaces the triangles of one mesh can have. Past it, a level's cook leaves a kind out and
// warns, and a mesh built at run time gives a triangle the nearest surface it holds.
inline constexpr std::size_t kMaxSurfacesOfMesh = 32;

// How one place on a body grips and bounces, and what it is made of.
struct BodySurface
{
    float Friction = kDefaultBodyFriction;
    float Restitution = kDefaultBodyRestitution;
    GameplayTagId Kind{}; // reported by hits and contacts; changes neither

    friend bool operator==(const BodySurface&, const BodySurface&) = default;
};

// Swept costs nothing until a body moves fast for its size, and the level is a shell: what crosses its
// surface within one step is through a wall of any thickness.
inline constexpr BodyMotionQuality kDefaultBodyMotionQuality = BodyMotionQuality::Swept;

// Metres per second a dynamic body stops at unless it is authored otherwise.
inline constexpr float kDefaultBodyMaxSpeed = 500.0f;
// The same for a character. Local collision sets reach far enough for one tick at this
// speed (docs/physics/local-collision.md, "Limits").
inline constexpr float kDefaultCharacterSpeedLimit = 50.0f;
// The lowest a character's speed limit composes to: a limit of zero would hold gravity too.
inline constexpr float kMinimumCharacterSpeedLimit = 1.0f;

// Below 1, so a body nobody thought about settles on the bottom.
inline constexpr float kDefaultBodyBuoyancy = 0.8f;

// Fluid as a body in it meets it: everywhere under the surface, in world space.
struct FluidMedium
{
    Plane Surface{};
    Vec3d Flow = Vec3d::Zero();
    float DensityScale = 1.0f;
    float LinearDrag = 0.0f;
    float AngularDrag = 0.0f;

    friend bool operator==(const FluidMedium&, const FluidMedium&) = default;
};

// Coarse collision category. Drives broadphase pairing: Static never pairs with
// Static, everything solid pairs with Static and Moving, Trigger reports overlap
// without resolving it. What collides with what past that is a CollisionFilter's.
enum class CollisionLayer : uint8_t
{
    Static = 0,
    Moving = 1,
    Character = 2,
    Trigger = 3,
    // Met only by a body, mover or query naming the body.
    LocalCollision = 4,
};

// What a body, a character or a query is, and what it responds to, as sets of channels
// (docs/physics/collision-channels.md).
struct CollisionFilter
{
    uint32_t Is = 0;
    uint32_t Meets = 0;

    friend bool operator==(const CollisionFilter&, const CollisionFilter&) = default;
};

[[nodiscard]] constexpr bool FiltersMeet(CollisionFilter a, CollisionFilter b)
{
    return (a.Is & b.Meets) != 0 && (b.Is & a.Meets) != 0;
}

inline constexpr uint32_t kCollisionChannelCount = 32;
// The bits below it are the engine's, two of them reserved.
inline constexpr uint32_t kFirstGameCollisionChannel = 8;

namespace CollisionChannels
{
inline constexpr uint32_t World = 1u << 0;
inline constexpr uint32_t Prop = 1u << 1;
inline constexpr uint32_t Character = 1u << 2;
inline constexpr uint32_t Shot = 1u << 3;
inline constexpr uint32_t Sight = 1u << 4;
inline constexpr uint32_t Debris = 1u << 5;
inline constexpr uint32_t Game = ~0u << kFirstGameCollisionChannel;
inline constexpr uint32_t All = ~0u;
}

// The engine's profiles meet every channel a game adds, so a game's own profiles say
// alone what its channels meet.
inline constexpr CollisionFilter kWorldCollision{
    .Is = CollisionChannels::World,
    .Meets = CollisionChannels::Prop | CollisionChannels::Character | CollisionChannels::Shot
        | CollisionChannels::Sight | CollisionChannels::Debris | CollisionChannels::Game,
};
inline constexpr CollisionFilter kPropCollision{
    .Is = CollisionChannels::Prop,
    .Meets = kWorldCollision.Meets | CollisionChannels::World,
};
inline constexpr CollisionFilter kCharacterCollision{
    .Is = CollisionChannels::Character,
    .Meets = kPropCollision.Meets,
};
// What a platform is: on World as well, so that debris rests on it.
inline constexpr CollisionFilter kPlatformCollision{
    .Is = CollisionChannels::World | CollisionChannels::Prop,
    .Meets = kPropCollision.Meets,
};
// Machines do not agree where debris is, so it touches nothing they have to agree about.
inline constexpr CollisionFilter kDebrisCollision{
    .Is = CollisionChannels::Debris,
    .Meets = CollisionChannels::World | CollisionChannels::Debris,
};

[[nodiscard]] constexpr CollisionFilter IgnoringDebris(CollisionFilter filter)
{
    filter.Meets &= ~CollisionChannels::Debris;
    return filter;
}

// A query answers to the body's side alone: what meets the channel it is on. What plays by the answer must not
// hear of debris.
inline constexpr CollisionFilter kAnyQuery =
    IgnoringDebris({ .Is = CollisionChannels::All, .Meets = CollisionChannels::All });
inline constexpr CollisionFilter kShotQuery{ .Is = CollisionChannels::Shot, .Meets = CollisionChannels::All };
inline constexpr CollisionFilter kSightQuery{ .Is = CollisionChannels::Sight, .Meets = CollisionChannels::All };

// What a body that names no profile has.
[[nodiscard]] constexpr CollisionFilter DefaultCollisionFilter(BodyMotion motion)
{
    switch (motion)
    {
    case BodyMotion::Static:
        return kWorldCollision;
    case BodyMotion::Kinematic:
        return kPlatformCollision;
    case BodyMotion::Dynamic:
        break;
    }
    return kPropCollision;
}

// The same for a sensor: machines do not agree about debris, and what a sensor tells of they must.
[[nodiscard]] constexpr CollisionFilter DefaultSensorFilter(BodyMotion motion)
{
    return IgnoringDebris(DefaultCollisionFilter(motion));
}

// Opaque handle to a body inside a PhysicsWorld. Mirrors the backend's body id
// width without exposing the backend type. Its invalid sentinel matches the
// backend's, so a default-constructed id is invalid (unlike StrongId, the all-
// ones value is the sentinel here because the backend treats index 0 as valid).
struct PhysicsBodyId
{
    static constexpr uint32_t kInvalid = 0xffffffffu;
    uint32_t Value = kInvalid;

    [[nodiscard]] bool IsValid() const { return Value != kInvalid; }
    friend bool operator==(PhysicsBodyId, PhysicsBodyId) = default;
};

// Who asked for a pair to pass through each other. Each undoes only what it asked for.
enum class PairExclusion : uint8_t
{
    Asked = 1 << 0,  // by code, a pair at a time
    Joined = 1 << 1, // by authored joints, whose ends do not collide
    Carried = 1 << 2, // by what carries a body, which it must not push or stand on
};

template <>
struct std::hash<PhysicsBodyId>
{
    std::size_t operator()(PhysicsBodyId id) const noexcept
    {
        return std::hash<uint32_t>{}(id.Value);
    }
};

// The static geometry a body, a character's sweep or a query meets: the level's static
// bodies, or in their place one local collision set, which has no body when it
// holds nothing (docs/physics/local-collision.md).
struct StaticCollisionSource
{
    bool UsesLocalSet = false;
    PhysicsBodyId LocalSet{};

    friend bool operator==(const StaticCollisionSource&, const StaticCollisionSource&) = default;
};

// A body-space or world-space pose in facade vocabulary. Also the frame type
// for driven pose constraints (see PhysicsConstraintTypes.h).
struct BodyTransform
{
    Vec3d Position;
    Quatf Rotation;

    bool operator==(const BodyTransform&) const = default;
};

// A body's pose and how it moves, in metres and radians a second.
struct BodyMotionState
{
    BodyTransform Pose;
    Vec3d Linear;
    Vec3d Angular;

    bool operator==(const BodyMotionState&) const = default;
};
