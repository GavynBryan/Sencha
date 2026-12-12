#include <math/geometry/3d/TriangleClip.h>

#include "ConvexPolygonClip.h"

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Plane.h>

#include <algorithm>
#include <array>

namespace
{
    void AppendFan(std::span<const Vec3d> polygon, std::vector<Vec3d>& triangles)
    {
        for (std::size_t corner = 2; corner < polygon.size(); ++corner)
        {
            triangles.push_back(polygon[0]);
            triangles.push_back(polygon[corner - 1]);
            triangles.push_back(polygon[corner]);
        }
    }

    template <typename ClipOne>
    std::vector<Vec3d> ClipEach(std::span<const Vec3d> triangles, const ClipOne& clip)
    {
        std::vector<Vec3d> kept;
        kept.reserve(triangles.size());
        for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
            AppendFan(clip(triangles.subspan(first, 3)), kept);
        return kept;
    }
}

std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Aabb3d& box)
{
    return ClipEach(triangles, [&](std::span<const Vec3d> triangle) { return ClipConvexPolygon(triangle, box); });
}

std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Plane& plane)
{
    return ClipEach(triangles, [&](std::span<const Vec3d> triangle) { return ClipConvexPolygon(triangle, plane); });
}

// The removed region is behind all five planes below: the aperture's own and
// one facing out of each side of its rectangle. Peeling off, in turn, the part
// in front of each splits a triangle into pieces that cover it once.
std::vector<Vec3d> CutTrianglesBehindAperture(std::span<const Vec3d> triangles, const ApertureFrame& frame)
{
    const Vec3d right = frame.Right * frame.HalfExtents.X;
    const Vec3d up = frame.Up * frame.HalfExtents.Y;
    const std::array<Plane, 5> sides{
        Plane::FromNormalAndPoint(frame.Normal, frame.Origin),
        Plane::FromNormalAndPoint(frame.Right, frame.Origin + right),
        Plane::FromNormalAndPoint(-frame.Right, frame.Origin - right),
        Plane::FromNormalAndPoint(frame.Up, frame.Origin + up),
        Plane::FromNormalAndPoint(-frame.Up, frame.Origin - up),
    };

    std::vector<Vec3d> kept;
    kept.reserve(triangles.size());
    std::vector<Vec3d> remainder;
    std::vector<Vec3d> piece;
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
    {
        remainder.assign(triangles.begin() + static_cast<std::ptrdiff_t>(first),
                         triangles.begin() + static_cast<std::ptrdiff_t>(first + 3));
        for (const Plane& side : sides)
        {
            const auto ahead = [&](const Vec3d& point) { return side.SignedDistanceTo(point); };
            const auto behind = [&](const Vec3d& point) { return -side.SignedDistanceTo(point); };
            if (std::ranges::all_of(remainder, [&](const Vec3d& point) { return ahead(point) >= 0.0f; }))
            {
                AppendFan(remainder, kept);
                remainder.clear();
                break;
            }
            if (std::ranges::all_of(remainder, [&](const Vec3d& point) { return ahead(point) <= 0.0f; }))
                continue;
            ClipConvexPolygonInto(remainder, ahead, piece);
            AppendFan(piece, kept);
            ClipConvexPolygonInto(remainder, behind, piece);
            remainder.swap(piece);
        }
    }
    return kept;
}
