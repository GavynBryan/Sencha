#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>

// The size of the largest of a vector's three components, whichever way it points.
[[nodiscard]] inline float LargestAxis(const Vec3d& value)
{
    return std::max({ std::abs(value.X), std::abs(value.Y), std::abs(value.Z) });
}
