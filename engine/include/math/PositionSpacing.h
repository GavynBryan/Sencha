#pragma once

#include <math/LargestAxis.h>
#include <math/Vec.h>

#include <cmath>
#include <limits>

// Metres between neighbouring stored coordinates at `metres` from the world's origin. It doubles each
// time the distance does.
[[nodiscard]] inline float StoredNumberSpacing(float metres)
{
    return std::nextafter(metres, std::numeric_limits<float>::infinity()) - metres;
}

// The same on the farthest axis of any position within `reach` metres of `position`.
[[nodiscard]] inline float PositionSpacing(const Vec3d& position, float reach = 0.0f)
{
    return StoredNumberSpacing(LargestAxis(position) + reach);
}
