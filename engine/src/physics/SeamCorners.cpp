#include "SeamCorners.h"

#include <math/geometry/3d/Plane.h>
#include <physics/PhysicsWorld.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    using Corners = std::array<Vec3d, 3>;

    // The cosine of the angle within which the backend takes two triangles for one surface, 5 degrees.
    constexpr float kOneSurface = 0.99619f;

    Corners TriangleAt(const SourcedTriangles& triangles, std::size_t triangle)
    {
        const auto first = triangles.Corners.begin() + static_cast<std::ptrdiff_t>(triangle * 3);
        return { first[0], first[1], first[2] };
    }

    Vec3d FacingOf(const Corners& corners)
    {
        const Vec3d across = (corners[1] - corners[0]).Cross(corners[2] - corners[0]);
        const float length = across.Magnitude();
        return length > 0.0f ? across / length : Vec3d::Zero();
    }

    struct Seam
    {
        // A corner on the seam, of a triangle that faces `Facing`.
        struct End
        {
            Vec3d At;
            Vec3d Facing;
        };

        Plane At;
        float OnPlane;
        float Apart;
        std::vector<Vec3d> Points{};
        std::vector<End> Ends{};

        [[nodiscard]] bool Holds(const Vec3d& point) const { return std::abs(At.SignedDistanceTo(point)) <= OnPlane; }

        // The seam's corner at `point`, which becomes one when there is none.
        Vec3d Share(const Vec3d& point)
        {
            const auto shared = std::ranges::find_if(
                Points, [&](const Vec3d& known) { return (known - point).Magnitude() <= Apart; });
            if (shared != Points.end())
                return *shared;
            Points.push_back(point);
            return point;
        }

        // The corners strictly between two of them of what carries on a surface facing `facing`, in order
        // from `from`.
        [[nodiscard]] std::vector<Vec3d> Between(const Vec3d& from, const Vec3d& to, const Vec3d& facing) const
        {
            const Vec3d edge = to - from;
            const float length = edge.Magnitude();
            const Vec3d along = edge / length;
            std::vector<std::pair<float, Vec3d>> found;
            for (const End& end : Ends)
            {
                const float distance = (end.At - from).Dot(along);
                if (distance > Apart && distance < length - Apart && end.Facing.Dot(facing) >= kOneSurface
                    && (from + along * distance - end.At).Magnitude() <= Apart)
                    found.emplace_back(distance, end.At);
            }
            std::ranges::sort(found, {}, &std::pair<float, Vec3d>::first);
            std::vector<Vec3d> between;
            for (const auto& [distance, point] : found)
                if (between.empty() || between.back() != point)
                    between.push_back(point);
            return between;
        }
    };

    // Which corner is off the seam, when the other two are on it.
    std::optional<std::size_t> CornerOffTheSeam(const Corners& corners, const Seam& seam)
    {
        std::optional<std::size_t> off;
        for (std::size_t corner = 0; corner < corners.size(); ++corner)
        {
            if (seam.Holds(corners[corner]))
                continue;
            if (off.has_value())
                return std::nullopt;
            off = corner;
        }
        return off;
    }

    bool HasArea(const Corners& corners)
    {
        return corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0];
    }
}

void ShareCornersOnPlane(SourcedTriangles& triangles, const Plane& plane, float onPlane, float apart)
{
    Seam seam{ plane, onPlane, apart };
    for (Vec3d& corner : triangles.Corners)
        if (seam.Holds(corner))
            corner = seam.Share(corner);
    for (std::size_t triangle = 0; triangle < triangles.Sources.size(); ++triangle)
    {
        const Corners corners = TriangleAt(triangles, triangle);
        for (const Vec3d& corner : corners)
            if (seam.Holds(corner))
                seam.Ends.push_back({ corner, FacingOf(corners) });
    }

    SourcedTriangles shared;
    shared.Corners.reserve(triangles.Corners.size());
    shared.Sources.reserve(triangles.Sources.size());
    const auto keep = [&](const Corners& corners, const TriangleSource& source) {
        if (!HasArea(corners))
            return;
        shared.Corners.insert(shared.Corners.end(), corners.begin(), corners.end());
        shared.Sources.push_back(source);
    };
    for (std::size_t triangle = 0; triangle < triangles.Sources.size(); ++triangle)
    {
        const Corners corners = TriangleAt(triangles, triangle);
        const TriangleSource& source = triangles.Sources[triangle];
        const std::optional<std::size_t> off = CornerOffTheSeam(corners, seam);
        if (!off.has_value() || !HasArea(corners))
        {
            keep(corners, source);
            continue;
        }
        const Vec3d& to = corners[(*off + 2) % 3];
        Vec3d from = corners[(*off + 1) % 3];
        for (const Vec3d& point : seam.Between(from, to, FacingOf(corners)))
        {
            keep({ corners[*off], from, point }, source);
            from = point;
        }
        keep({ corners[*off], from, to }, source);
    }
    triangles = std::move(shared);
}
