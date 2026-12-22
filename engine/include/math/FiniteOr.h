#pragma once

#include <cmath>

// `value`, or `fallback` when it is infinite or not a number.
[[nodiscard]] inline float FiniteOr(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}
