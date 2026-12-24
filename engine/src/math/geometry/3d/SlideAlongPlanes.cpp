#include <math/geometry/3d/SlideAlongPlanes.h>

#include <math/geometry/3d/Plane.h>

#include <algorithm>

namespace
{
// Of the motion's length: what goes into a plane by less does so by rounding.
constexpr float kIntoByRounding = 1.0e-4f;
// The squared sine of the least angle between two planes that meet in an edge.
constexpr float kLeastEdge = 1.0e-6f;
} // namespace

Vec3d SlideAlongPlanes(const Vec3d& motion, std::span<const Vec3d> normals)
{
    const float allowed = -kIntoByRounding * motion.Magnitude();
    const auto goesIntoNone = [&](const Vec3d& way) {
        return std::ranges::all_of(normals, [&](const Vec3d& normal) { return way.Dot(normal) >= allowed; });
    };

    if (goesIntoNone(motion))
        return motion;
    for (const Vec3d& normal : normals)
        if (const Vec3d along = ProjectOntoPlane(motion, normal); motion.Dot(normal) < 0.0f && goesIntoNone(along))
            return along;

    // Two planes hold it, and it can only follow the edge between them.
    Vec3d best = Vec3d::Zero();
    for (std::size_t first = 0; first < normals.size(); ++first)
        for (std::size_t second = first + 1; second < normals.size(); ++second)
        {
            const Vec3d edge = normals[first].Cross(normals[second]);
            if (edge.SqrMagnitude() < kLeastEdge)
                continue;
            const Vec3d along = edge * (motion.Dot(edge) / edge.SqrMagnitude());
            if (goesIntoNone(along) && along.Dot(motion) > best.Dot(motion))
                best = along;
        }
    return best;
}
