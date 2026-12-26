#pragma once

#include <math/Quat.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// How much of a turn is about the unit `axis`, in radians from minus half a turn to half a turn.
[[nodiscard]] inline float TwistAbout(const Quatf& turn, const Vec3d& axis)
{
    const float twist = 2.0f * std::atan2(Vec3d(turn.X, turn.Y, turn.Z).Dot(axis), turn.W);
    return std::remainder(twist, 2.0f * std::numbers::pi_v<float>);
}

// How far a turn leans the unit `axis` from where it was, in radians.
[[nodiscard]] inline float SwingFrom(const Quatf& turn, const Vec3d& axis)
{
    return std::acos(std::clamp(axis.Dot(turn.RotateVector(axis)), -1.0f, 1.0f));
}
