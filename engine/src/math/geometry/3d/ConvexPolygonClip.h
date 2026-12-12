#pragma once

#include <math/Vec.h>

#include <span>
#include <vector>

// The one convex polygon clip: keeps the part of `polygon` where `distance` is
// not negative, its boundary included, in the polygon's winding.
template <typename Distance>
void ClipConvexPolygonInto(std::span<const Vec3d> polygon, const Distance& distance, std::vector<Vec3d>& kept)
{
    kept.clear();
    for (std::size_t i = 0; i < polygon.size(); ++i)
    {
        const Vec3d& from = polygon[i];
        const Vec3d& to = polygon[(i + 1) % polygon.size()];
        const float a = distance(from);
        const float b = distance(to);
        if (a >= 0.0f)
            kept.push_back(from);
        if ((a > 0.0f && b < 0.0f) || (a < 0.0f && b > 0.0f))
            kept.push_back(from + (to - from) * (a / (a - b)));
    }
}
