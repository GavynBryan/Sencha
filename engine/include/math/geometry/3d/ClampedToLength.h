#pragma once

#include <math/Vec.h>

#include <cmath>

// `value`, shortened to `most` where it is longer.
[[nodiscard]] inline Vec3d ClampedToLength(const Vec3d& value, float most)
{
    const float squared = value.SqrMagnitude();
    return squared > most * most ? value * (most / std::sqrt(squared)) : value;
}
