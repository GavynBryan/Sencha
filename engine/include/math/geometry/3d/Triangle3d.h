#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

struct Triangle3d
{
    Vec3d V0;
    Vec3d V1;
    Vec3d V2;
};

[[nodiscard]] Aabb3d BoundsOf(const Triangle3d& triangle);

// Square to the triangle by its winding, twice its area long.
[[nodiscard]] Vec3d AreaNormalOf(const Triangle3d& triangle);

// The point itself when it lies in the triangle.
[[nodiscard]] Vec3d NearestPointOnTriangle(const Vec3d& point, const Triangle3d& triangle);

// Whether any part of the triangle lies in the box, its boundary included.
[[nodiscard]] bool TriangleMeetsBounds(const Triangle3d& triangle, const Aabb3d& bounds);
