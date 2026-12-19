#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <physics/PhysicsTypes.h>

class World;
struct Aim;
struct BodyCarry;

// Radians about world up that the carrier faces: its look, or its own turn without one.
[[nodiscard]] float CarrierYaw(const World& world, EntityId carrier);

// Radians about world up, and above the horizon, at which a body is held round its carrier's aim.
struct CarryHeading
{
    float Yaw = 0.0f;
    float Pitch = 0.0f;
};

// Where the carrier faces. An aim far up or down counts only as far as keeps the body off the
// carrier's head and feet.
[[nodiscard]] CarryHeading CarryHeadingOf(const World& world, EntityId carrier, const Aim& aim);

// Where the middle of the body's bounds is held at `heading`, and how the body is turned.
[[nodiscard]] BodyTransform CarryTarget(const BodyCarry& carry, const Vec3d& origin, const CarryHeading& heading,
                                        const Aabb3d& localBounds);

// How fast a body can be brought round its carrier.
struct SwingLimits
{
    float Speed = 0.0f;        // radians per second
    float Acceleration = 0.0f; // radians per second squared
};

// The most that `force` turns `mass` at `arm` metres without its leaving the arc.
[[nodiscard]] SwingLimits SwingLimitsOf(float force, float mass, float arm);

// The heading a body is held at, which follows its carrier's within limits.
struct CarrySwing
{
    CarryHeading Heading{};
    CarryHeading Rate{}; // radians per second

    void Follow(const CarryHeading& wanted, const SwingLimits& round, const SwingLimits& upDown, float dt);
};

// The place a body is held from. It goes with its carrier, and comes after whatever else moves the aim, a
// crouch or a step up, only as quickly as the body can be brought.
struct CarryOrigin
{
    Vec3d Place = Vec3d::Zero();
    Vec3d Catching = Vec3d::Zero(); // metres per second beyond the carrier's own

    // `level` and `upDown` are metres per second squared.
    void Follow(const Vec3d& wanted, const Vec3d& velocity, float level, float upDown, float dt);
};

// What `carrier` carries; none when that is nothing or is not here.
[[nodiscard]] EntityId CarriedBy(const World& world, EntityId carrier);
// Who carries `body`, or none.
[[nodiscard]] EntityId CarrierOf(const World& world, EntityId body);
