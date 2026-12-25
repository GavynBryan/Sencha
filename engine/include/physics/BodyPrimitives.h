#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsTypes.h>

#include <vector>

class PhysicsWorld;

enum class BodyPrimitiveRole : uint8_t
{
    Solid,
    Sensor,
    Character, // a capsule, or a part of what shots strike in its place
};

// One primitive of a body as it is this moment, for whatever shows or inspects collision.
struct BodyPrimitive
{
    CollisionShape Shape{}; // Center and Orientation are in the world
    PhysicsBodyId Body{};
    BodyMotion Motion = BodyMotion::Static;
    BodyPrimitiveRole Role = BodyPrimitiveRole::Solid;
    bool Asleep = false;
    CollisionFilter Collision{};
};

// Of every body that may meet `box`, appended to `out`. Triangle meshes are left out, and so are the copies kept at
// links, which stand for bodies already here.
void CollectBodyPrimitives(const PhysicsWorld& world, const Aabb3d& box, std::vector<BodyPrimitive>& out);
