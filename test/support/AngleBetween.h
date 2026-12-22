#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <cmath>

// Radians, the shortest way round.
[[nodiscard]] inline float AngleBetween(const Quatf& a, const Quatf& b)
{
    const Quatf between = a.Conjugate() * b;
    return 2.0f * std::atan2(Vec3d(between.X, between.Y, between.Z).Magnitude(), std::abs(between.W));
}
