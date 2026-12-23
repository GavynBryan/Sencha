#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <type_traits>
#include <vector>

// Keeps the part of a convex `polygon` where `distance` is not negative, its boundary included, in the
// polygon's winding. `cornerAtCrossing(from, to, fromDistance, toDistance)` makes the corner where an
// edge crosses the boundary.
template <typename Corner, typename Distance, typename CornerAtCrossing>
void ClipConvexPolygonInto(std::type_identity_t<std::span<const Corner>> polygon, const Distance& distance,
                           const CornerAtCrossing& cornerAtCrossing, std::vector<Corner>& kept)
{
    kept.clear();
    for (std::size_t i = 0; i < polygon.size(); ++i)
    {
        const Corner& from = polygon[i];
        const Corner& to = polygon[(i + 1) % polygon.size()];
        const float a = distance(from);
        const float b = distance(to);
        if (a >= 0.0f)
            kept.push_back(from);
        if ((a > 0.0f && b < 0.0f) || (a < 0.0f && b > 0.0f))
            kept.push_back(cornerAtCrossing(from, to, a, b));
    }
}

template <typename Distance>
void ClipConvexPolygonInto(std::span<const Vec3d> polygon, const Distance& distance, std::vector<Vec3d>& kept)
{
    const auto between = [](const Vec3d& from, const Vec3d& to, float a, float b) {
        return from + (to - from) * (a / (a - b));
    };
    ClipConvexPolygonInto(polygon, distance, between, kept);
}

// The same clip where the pieces are drawn. A corner within `onBoundary` of the boundary is on it, so
// no cut leaves a sliver, and a polygon that only touches the boundary leaves nothing.
template <typename Corner, typename Distance, typename CornerAtCrossing>
void ClipConvexPolygonWithoutSliversInto(std::type_identity_t<std::span<const Corner>> polygon,
                                         const Distance& distance, float onBoundary, const CornerAtCrossing& cornerAtCrossing,
                                         std::vector<Corner>& kept)
{
    const auto snapped = [&](const Corner& corner) {
        const float exact = distance(corner);
        return std::abs(exact) <= onBoundary ? 0.0f : exact;
    };
    kept.clear();
    if (std::ranges::any_of(polygon, [&](const Corner& corner) { return snapped(corner) > 0.0f; }))
        ClipConvexPolygonInto(polygon, snapped, cornerAtCrossing, kept);
}

// Calls `visit` with the corners of the triangles that fill a convex polygon, three to a triangle, in
// its winding.
template <typename Visit>
void ForEachFanCorner(std::size_t polygonCorners, Visit&& visit)
{
    for (std::size_t corner = 2; corner < polygonCorners; ++corner)
    {
        visit(std::size_t{ 0 });
        visit(corner - 1);
        visit(corner);
    }
}
