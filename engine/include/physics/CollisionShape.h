#pragma once

#include <cstdint>

#include <core/identity/StrongId.h>
#include <math/Quat.h>
#include <math/Vec.h>

// Handle into a CollisionShapeCache for a cooked triangle-mesh shape (static
// brush collision). Zero is invalid. Primitive colliders describe their shape
// inline below and leave this unset.
using CollisionShapeHandle = StrongId<struct CollisionShapeTag, uint32_t>;

//=============================================================================
// CollisionShape
//
// Backend-free description of a collision volume. PhysicsWorld translates it to
// the backend shape when a body is created. Primitives are described inline;
// cooked meshes (static brush collision) are referenced by handle and resolved
// through CollisionShapeCache (added with the cook path).
//=============================================================================

enum class CollisionShapeType : uint8_t
{
    Sphere = 0,
    Box = 1,
    Capsule = 2,
};

struct CollisionShape
{
    CollisionShapeType Type = CollisionShapeType::Box;

    // Box: half extents on each axis. Sphere/Capsule: Radius. Capsule: HalfHeight
    // is the half length of the cylindrical mid-section (caps are added on top),
    // so total height is 2 * (HalfHeight + Radius), matching the backend.
    Vec3d HalfExtents = Vec3d::One();
    float Radius = 0.5f;
    float HalfHeight = 0.5f;

    // The primitive's pose in its body's frame.
    Vec3d Center = Vec3d::Zero();
    Quatf Orientation = Quatf::Identity();

    friend bool operator==(const CollisionShape&, const CollisionShape&) = default;

    [[nodiscard]] bool IsCentered() const
    {
        return Center == Vec3d::Zero() && Orientation == Quatf::Identity();
    }

    static CollisionShape MakeSphere(float radius)
    {
        CollisionShape s;
        s.Type = CollisionShapeType::Sphere;
        s.Radius = radius;
        return s;
    }

    static CollisionShape MakeBox(const Vec3d& halfExtents)
    {
        CollisionShape s;
        s.Type = CollisionShapeType::Box;
        s.HalfExtents = halfExtents;
        return s;
    }

    static CollisionShape MakeCapsule(float radius, float halfHeight)
    {
        CollisionShape s;
        s.Type = CollisionShapeType::Capsule;
        s.Radius = radius;
        s.HalfHeight = halfHeight;
        return s;
    }
};

// The radius of the smallest sphere about the body's origin that holds the shape.
[[nodiscard]] float CollisionShapeBoundingRadius(const CollisionShape& shape);

// How far the shape goes from the body's origin along a unit direction in the body's frame.
[[nodiscard]] float CollisionShapeReach(const CollisionShape& shape, const Vec3d& unitDirection);

// From a point in the body's frame to the nearest of the shape, zero inside it.
[[nodiscard]] float CollisionShapeDistance(const CollisionShape& shape, const Vec3d& point);

// Whether a point in the body's frame is in the shape or on it.
[[nodiscard]] bool CollisionShapeHolds(const CollisionShape& shape, const Vec3d& point);

// In cubic metres.
[[nodiscard]] float CollisionShapeVolume(const CollisionShape& shape);

// The shape as an entity scaled by `scale` holds it: an authored collider is in
// its entity's frame, so it grows and shrinks with the entity as its mesh does.
// A box along its own axes takes each axis's scale exactly; a box turned against
// a non-uniform scale takes the scale its own axes see, the nearest a box can
// hold. A sphere takes the largest axis; a capsule its axis's scale for the
// length and the largest of the others for the radius. Negative scale mirrors,
// which a primitive cannot show, so only magnitudes count.
[[nodiscard]] CollisionShape ScaledCollisionShape(const CollisionShape& shape, const Vec3d& scale);
