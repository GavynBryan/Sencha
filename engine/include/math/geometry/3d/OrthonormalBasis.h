#pragma once

#include <math/Vec.h>

#include <cmath>
#include <utility>

// Two unit directions square to unit `normal` and to each other, the same for a given normal every
// time. The first leans along world x, or along y where the normal itself nearly runs along x.
[[nodiscard]] inline std::pair<Vec3d, Vec3d> OrthonormalBasisOf(const Vec3d& normal)
{
    const Vec3d side = std::abs(normal.X) < 0.9f ? Vec3d::Right() : Vec3d::Up();
    const Vec3d across = (side - normal * side.Dot(normal)).Normalized();
    return { across, across.Cross(normal) };
}
