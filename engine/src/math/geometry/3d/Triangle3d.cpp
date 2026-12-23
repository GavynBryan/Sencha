#include <math/geometry/3d/Triangle3d.h>

#include <math/geometry/Segment.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    // Whether `axis` holds the triangle, given relative to the box's centre, apart from the box.
    bool SeparatesFromBox(const Vec3d& axis, const std::array<Vec3d, 3>& corners, const Vec3d& halfExtent)
    {
        const float a = corners[0].Dot(axis);
        const float b = corners[1].Dot(axis);
        const float c = corners[2].Dot(axis);
        const float reach = halfExtent.X * std::abs(axis.X) + halfExtent.Y * std::abs(axis.Y)
                          + halfExtent.Z * std::abs(axis.Z);
        return std::min({ a, b, c }) > reach || std::max({ a, b, c }) < -reach;
    }

    Vec3d NearestPointOnSegment(const Vec3d& point, const Vec3d& from, const Vec3d& to)
    {
        return from + (to - from) * SegmentClosestT(point, from, to);
    }
}

Aabb3d BoundsOf(const Triangle3d& triangle)
{
    Aabb3d bounds(triangle.V0, triangle.V0);
    bounds.ExpandToInclude(triangle.V1);
    bounds.ExpandToInclude(triangle.V2);
    return bounds;
}

Vec3d CentroidOf(const Triangle3d& triangle)
{
    return (triangle.V0 + triangle.V1 + triangle.V2) / 3.0f;
}

Vec3d AreaNormalOf(const Triangle3d& triangle)
{
    return (triangle.V1 - triangle.V0).Cross(triangle.V2 - triangle.V0) * 0.5f;
}

Vec3d AreaNormalOf(std::span<const Vec3d> polygon)
{
    Vec3d normal;
    for (std::size_t i = 2; i < polygon.size(); ++i)
        normal += AreaNormalOf(Triangle3d{ polygon[0], polygon[i - 1], polygon[i] });
    return normal;
}

bool FacesDirection(const Vec3d& areaNormal, const Vec3d& direction, float leastCosine)
{
    const float along = areaNormal.Dot(direction);
    return along > 0.0f && along >= leastCosine * areaNormal.Magnitude();
}

Vec3d NearestPointOnTriangle(const Vec3d& point, const Triangle3d& triangle)
{
    const std::array<Vec3d, 3> corners = { triangle.V0, triangle.V1, triangle.V2 };
    const Vec3d normal = AreaNormalOf(triangle);
    bool overFace = normal.SqrMagnitude() > 0.0f;
    for (std::size_t i = 0; i < corners.size() && overFace; ++i)
    {
        const Vec3d edge = corners[(i + 1) % 3] - corners[i];
        overFace = edge.Cross(point - corners[i]).Dot(normal) >= 0.0f;
    }
    if (overFace)
        return point - normal * ((point - corners[0]).Dot(normal) / normal.SqrMagnitude());

    Vec3d nearest = NearestPointOnSegment(point, corners[0], corners[1]);
    for (const std::size_t i : { 1u, 2u })
    {
        const Vec3d candidate = NearestPointOnSegment(point, corners[i], corners[(i + 1) % 3]);
        if (Vec3d::SqrDistance(candidate, point) < Vec3d::SqrDistance(nearest, point))
            nearest = candidate;
    }
    return nearest;
}

bool TriangleMeetsBounds(const Triangle3d& triangle, const Aabb3d& bounds)
{
    if (!BoundsOf(triangle).Intersects(bounds))
        return false;

    const Vec3d centre = bounds.Center();
    const Vec3d halfExtent = bounds.HalfExtent();
    const std::array<Vec3d, 3> corners = { triangle.V0 - centre, triangle.V1 - centre, triangle.V2 - centre };
    if (SeparatesFromBox(AreaNormalOf(triangle), corners, halfExtent))
        return false;

    const std::array<Vec3d, 3> axes = { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) };
    for (std::size_t i = 0; i < corners.size(); ++i)
        for (const Vec3d& axis : axes)
            if (SeparatesFromBox(axis.Cross(corners[(i + 1) % 3] - corners[i]), corners, halfExtent))
                return false;
    return true;
}
