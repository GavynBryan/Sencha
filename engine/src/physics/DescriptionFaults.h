#pragma once

// Internal: what the checks of joint, driven pose and vehicle descriptions share.

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>

// No component is infinite, NaN or too large to square.
[[nodiscard]] inline bool IsUsable(const Vec3d& point)
{
    return std::isfinite(point.SqrMagnitude());
}

[[nodiscard]] inline bool IsUsableSpring(float frequencyHz, float dampingRatio)
{
    return std::isfinite(frequencyHz) && frequencyHz > 0.0f && std::isfinite(dampingRatio) && dampingRatio >= 0.0f;
}

// The first that is one. Every kind of fault calls none of them None.
template <typename Fault>
[[nodiscard]] Fault FirstFault(std::initializer_list<Fault> faults)
{
    const auto found = std::ranges::find_if(faults, [](Fault fault) { return fault != Fault::None; });
    return found != faults.end() ? *found : Fault::None;
}
