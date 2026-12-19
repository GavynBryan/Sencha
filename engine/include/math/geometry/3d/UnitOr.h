#pragma once

#include <math/Vec.h>

// `direction` at length one, or `fallback` when it is too short to point anywhere.
[[nodiscard]] inline Vec3d UnitOr(const Vec3d& direction, const Vec3d& fallback)
{
    constexpr float shortestSquared = 1.0e-8f;
    return direction.SqrMagnitude() > shortestSquared ? direction.Normalized() : fallback;
}
