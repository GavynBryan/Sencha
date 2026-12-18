#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <physics/PhysicsTypes.h>

class World;
struct Aim;
struct BodyCarry;

// Radians about world up that the carrier faces: its look, or its own turn without one.
[[nodiscard]] float CarrierYaw(const World& world, EntityId carrier);

// Where the middle of the body's bounds is held, and how the body is turned. An aim far up or
// down counts only as far as keeps the body off the carrier's head and feet.
[[nodiscard]] BodyTransform CarryTarget(const BodyCarry& carry, const Aim& aim, float yaw, const Aabb3d& localBounds);

// What `carrier` carries; none when that is nothing or is not here.
[[nodiscard]] EntityId CarriedBy(const World& world, EntityId carrier);
// Who carries `body`, or none.
[[nodiscard]] EntityId CarrierOf(const World& world, EntityId body);
