#pragma once

#include <math/Vec.h>

#include <cmath>

// How far from its centre along the unit `direction` a capsule reaches, its axis along the unit `up`.
[[nodiscard]] inline float CapsuleReachAlong(const Vec3d& direction, float radius, float halfSegment, const Vec3d& up)
{
    return radius + halfSegment * std::abs(direction.Dot(up));
}
