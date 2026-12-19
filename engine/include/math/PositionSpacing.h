#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <limits>

// Metres between neighbouring stored coordinates on the farthest axis of any position within `reach`
// metres of `position`. It doubles each time the distance from the world's origin does.
[[nodiscard]] inline float PositionSpacing(const Vec3d& position, float reach = 0.0f)
{
    const float farthest = std::max({ std::abs(position.X), std::abs(position.Y), std::abs(position.Z) }) + reach;
    return std::nextafter(farthest, std::numeric_limits<float>::infinity()) - farthest;
}
