#pragma once

#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>

// Zero inside the box.
[[nodiscard]] inline float DistanceToBounds(const Vec3d& point, const Aabb3d& bounds)
{
    const Vec3d outside(std::max({ bounds.Min.X - point.X, 0.0f, point.X - bounds.Max.X }),
                        std::max({ bounds.Min.Y - point.Y, 0.0f, point.Y - bounds.Max.Y }),
                        std::max({ bounds.Min.Z - point.Z, 0.0f, point.Z - bounds.Max.Z }));
    return outside.Magnitude();
}
