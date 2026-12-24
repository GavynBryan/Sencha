#include <physics/CollisionShape.h>

#include <algorithm>
#include <cmath>
#include <numbers>

float CollisionShapeBoundingRadius(const CollisionShape& shape)
{
    float extent = 0.0f;
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere: extent = shape.Radius; break;
    case CollisionShapeType::Box: extent = shape.HalfExtents.Magnitude(); break;
    case CollisionShapeType::Capsule: extent = shape.HalfHeight + shape.Radius; break;
    }
    return shape.Center.Magnitude() + extent;
}

float CollisionShapeReach(const CollisionShape& shape, const Vec3d& unitDirection)
{
    // The direction as the shape's own axes see it.
    const Vec3d own = shape.Orientation.Inverse().RotateVector(unitDirection);
    float extent = 0.0f;
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere: extent = shape.Radius; break;
    case CollisionShapeType::Box:
        extent = shape.HalfExtents.X * std::abs(own.X) + shape.HalfExtents.Y * std::abs(own.Y)
            + shape.HalfExtents.Z * std::abs(own.Z);
        break;
    case CollisionShapeType::Capsule: extent = shape.HalfHeight * std::abs(own.Y) + shape.Radius; break;
    }
    return shape.Center.Dot(unitDirection) + extent;
}

bool CollisionShapeHolds(const CollisionShape& shape, const Vec3d& point)
{
    const Vec3d own = shape.Orientation.Inverse().RotateVector(point - shape.Center);
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere: return own.SqrMagnitude() <= shape.Radius * shape.Radius;
    case CollisionShapeType::Box:
        return std::abs(own.X) <= shape.HalfExtents.X && std::abs(own.Y) <= shape.HalfExtents.Y
            && std::abs(own.Z) <= shape.HalfExtents.Z;
    case CollisionShapeType::Capsule:
    {
        const Vec3d fromAxis(own.X, std::max(std::abs(own.Y) - shape.HalfHeight, 0.0f), own.Z);
        return fromAxis.SqrMagnitude() <= shape.Radius * shape.Radius;
    }
    }
    return false;
}

float CollisionShapeVolume(const CollisionShape& shape)
{
    const float circle = std::numbers::pi_v<float> * shape.Radius * shape.Radius;
    const float sphere = circle * shape.Radius * 4.0f / 3.0f;
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere: return sphere;
    case CollisionShapeType::Box: return 8.0f * shape.HalfExtents.X * shape.HalfExtents.Y * shape.HalfExtents.Z;
    case CollisionShapeType::Capsule: return sphere + circle * 2.0f * shape.HalfHeight;
    }
    return 0.0f;
}

CollisionShape ScaledCollisionShape(const CollisionShape& shape, const Vec3d& scale)
{
    const Vec3d magnitude(std::abs(scale.X), std::abs(scale.Y), std::abs(scale.Z));
    if (magnitude == Vec3d::One())
        return shape;

    CollisionShape scaled = shape;
    scaled.Center = Vec3d(shape.Center.X * scale.X, shape.Center.Y * scale.Y, shape.Center.Z * scale.Z);
    const auto stretchAlong = [&](const Vec3d& axis) {
        const Vec3d along = shape.Orientation.RotateVector(axis);
        return Vec3d(along.X * scale.X, along.Y * scale.Y, along.Z * scale.Z).Magnitude();
    };
    const Vec3d own(stretchAlong(Vec3d(1.0f, 0.0f, 0.0f)), stretchAlong(Vec3d(0.0f, 1.0f, 0.0f)),
                    stretchAlong(Vec3d(0.0f, 0.0f, 1.0f)));
    switch (shape.Type)
    {
    case CollisionShapeType::Box:
        scaled.HalfExtents = Vec3d(shape.HalfExtents.X * own.X, shape.HalfExtents.Y * own.Y,
                                   shape.HalfExtents.Z * own.Z);
        break;
    case CollisionShapeType::Sphere:
        scaled.Radius = shape.Radius * std::max({ magnitude.X, magnitude.Y, magnitude.Z });
        break;
    case CollisionShapeType::Capsule:
        scaled.Radius = shape.Radius * std::max(own.X, own.Z);
        scaled.HalfHeight = shape.HalfHeight * own.Y;
        break;
    }
    return scaled;
}
