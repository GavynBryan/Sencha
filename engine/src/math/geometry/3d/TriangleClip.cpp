#include <math/geometry/3d/TriangleClip.h>

#include "ConvexPolygonClip.h"

#include <math/geometry/3d/Aabb3d.h>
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

    bool IsFlushWith(std::span<const Vec3d> polygon, const Plane& plane, float flush)
    {
        return std::ranges::all_of(polygon,
                                   [&](const Vec3d& point) { return plane.SignedDistanceTo(point) <= flush; });
    }

    // The four sides of an aperture's prism, each facing out of it.
    // A face lying on one is inside: a floor level with the opening's sill ends at the plane.
    class PrismSides
    {
    public:
        PrismSides(const ApertureFrame& frame, float onASide)
            : OnASide(onASide)
        {
            const Vec3d right = frame.Right * frame.HalfExtents.X;
            const Vec3d up = frame.Up * frame.HalfExtents.Y;
            Sides = { Plane::FromNormalAndPoint(frame.Right, frame.Origin + right),
                      Plane::FromNormalAndPoint(-frame.Right, frame.Origin - right),
                      Plane::FromNormalAndPoint(frame.Up, frame.Origin + up),
                      Plane::FromNormalAndPoint(-frame.Up, frame.Origin - up) };
        }

        // Adds what lies outside the prism to `outside` as triangles that cover it once, by peeling off in
        // turn the part in front of each side, and returns what is left inside until the next call.
        std::span<const Vec3d> PeelOutside(std::span<const Vec3d> polygon, std::vector<Vec3d>& outside)
        {
            Remainder.assign(polygon.begin(), polygon.end());
            for (const Plane& side : Sides)
            {
                const auto ahead = [&](const Vec3d& point) { return side.SignedDistanceTo(point); };
                const auto behind = [&](const Vec3d& point) { return -side.SignedDistanceTo(point); };
                if (std::ranges::all_of(Remainder, [&](const Vec3d& point) { return ahead(point) <= OnASide; }))
                    continue;
                if (std::ranges::all_of(Remainder, [&](const Vec3d& point) { return ahead(point) >= 0.0f; }))
                {
                    AppendFan(Remainder, outside);
                    return {};
                }
                ClipConvexPolygonInto(Remainder, ahead, Piece);
                AppendFan(Piece, outside);
                ClipConvexPolygonInto(Remainder, behind, Piece);
                Remainder.swap(Piece);
            }
            return Remainder;
        }

    private:
        float OnASide;
        std::array<Plane, 4> Sides;
        std::vector<Vec3d> Remainder;
        std::vector<Vec3d> Piece;
    };
}

std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Aabb3d& box)
{
    return ClipEach(triangles, [&](std::span<const Vec3d> triangle) { return ClipConvexPolygon(triangle, box); });
}

std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Plane& plane)
{
    return ClipEach(triangles, [&](std::span<const Vec3d> triangle) { return ClipConvexPolygon(triangle, plane); });
}

std::vector<Vec3d> ClipTrianglesClearOf(std::span<const Vec3d> triangles, const Plane& plane, float flush)
{
    return ClipEach(triangles, [&](std::span<const Vec3d> triangle) {
        std::vector<Vec3d> piece = ClipConvexPolygon(triangle, plane);
        if (IsFlushWith(piece, plane, flush))
            piece.clear();
        return piece;
    });
}

std::vector<Vec3d> CutTrianglesAtAperture(std::span<const Vec3d> triangles, const ApertureCut& cut)
{
    const ApertureFrame& frame = cut.Opening;
    const float flush = cut.Flush;
    const Plane plane = Plane::FromNormalAndPoint(frame.Normal, frame.Origin);
    const Plane facingBack = Plane::FromNormalAndPoint(-frame.Normal, frame.Origin);
    const auto ahead = [&](const Vec3d& point) { return plane.SignedDistanceTo(point); };
    const auto behind = [&](const Vec3d& point) { return facingBack.SignedDistanceTo(point); };
    PrismSides prism(frame, cut.OnASide);
    PrismSides wallPrism(cut.WallOpening, cut.OnASide);

    std::vector<Vec3d> kept;
    kept.reserve(triangles.size());
    std::vector<Vec3d> piece;
    std::vector<Vec3d> outside;
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
    {
        const std::span<const Vec3d> triangle = triangles.subspan(first, 3);
        outside.clear();
        const std::span<const Vec3d> inWall = wallPrism.PeelOutside(triangle, outside);
        if (!inWall.empty() && IsFlushWith(inWall, plane, flush) && IsFlushWith(inWall, facingBack, flush))
        {
            kept.insert(kept.end(), outside.begin(), outside.end());
            continue;
        }
        ClipConvexPolygonInto(triangle, ahead, piece);
        outside.clear();
        const std::span<const Vec3d> inside = wallPrism.PeelOutside(piece, outside);
        if (!inside.empty() && IsFlushWith(inside, plane, flush))
            kept.insert(kept.end(), outside.begin(), outside.end());
        else
            AppendFan(piece, kept);

        if (std::ranges::all_of(triangle, [&](const Vec3d& point) { return ahead(point) >= 0.0f; }))
            continue;
        ClipConvexPolygonInto(triangle, behind, piece);
        (void)prism.PeelOutside(piece, kept);
    }
    return kept;
}
