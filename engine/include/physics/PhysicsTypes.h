#pragma once

#include <cstddef>
#include <array>
#include <cstdint>

#include <core/metadata/EnumSchema.h>
#include <math/Quat.h>
#include <math/Vec.h>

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
        EnumValue{ BodyMotionQuality::Discrete, "discrete", {}, "Tested where each step ends: a small, fast body can pass through a thin wall." },
        EnumValue{ BodyMotionQuality::Swept, "swept", {}, "A dynamic body is swept along each step, so it stops at a wall it would pass. Costs more." },
    };
};

// What a body's surface gives a contact unless it is authored otherwise.
inline constexpr float kDefaultBodyFriction = 0.2f;
inline constexpr float kDefaultBodyRestitution = 0.0f;

// Metres per second a dynamic body stops at unless it is authored otherwise.
inline constexpr float kDefaultBodyMaxSpeed = 500.0f;
// The same for a character. Local collision sets reach far enough for one tick at this
// speed (docs/physics/local-collision.md, "Limits").
inline constexpr float kDefaultCharacterSpeedLimit = 50.0f;
// The lowest a character's speed limit composes to: a limit of zero would hold gravity too.
inline constexpr float kMinimumCharacterSpeedLimit = 1.0f;

// Coarse collision category. Drives broadphase pairing: Static never pairs with
// Static, everything solid pairs with Static and Moving, Trigger reports overlap
// without resolving it. A fixed, mechanical set; gameplay collision rules layer
// on top of contacts, not by inventing new layers here.
enum class CollisionLayer : uint8_t
{
    Static = 0,
    Moving = 1,
    Character = 2,
    Trigger = 3,
    // Met only by a body, mover or query naming the body.
    LocalCollision = 4,
};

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
};
