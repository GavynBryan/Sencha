#pragma once

#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>

// The point itself inside the box.
[[nodiscard]] inline Vec3d NearestPointInBounds(const Vec3d& point, const Aabb3d& bounds)
{
    return Vec3d(std::clamp(point.X, bounds.Min.X, bounds.Max.X), std::clamp(point.Y, bounds.Min.Y, bounds.Max.Y),
                 std::clamp(point.Z, bounds.Min.Z, bounds.Max.Z));
}

// Zero inside the box.
[[nodiscard]] inline float DistanceToBounds(const Vec3d& point, const Aabb3d& bounds)
{
    return (NearestPointInBounds(point, bounds) - point).Magnitude();
}

// The box with every face `distance` further out.
[[nodiscard]] inline Aabb3d GrownBy(const Aabb3d& bounds, float distance)
{
    const Vec3d margin(distance, distance, distance);
    return Aabb3d(bounds.Min - margin, bounds.Max + margin);
}
