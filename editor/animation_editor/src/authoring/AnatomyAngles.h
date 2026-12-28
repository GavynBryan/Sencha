#pragma once

#include <math/Angle.h>

#include <algorithm>
#include <cmath>

// How the angles of a joint are rounded to what somebody would choose. All in radians, and at most half a turn.

inline constexpr float kWidestAngle = ToRadians(180.0f);
// A clip that turns to 60 degrees comes back as a hair more.
inline constexpr float kAngleRounding = ToRadians(0.01f);

[[nodiscard]] inline float UpToAWholeDegree(float angle)
{
    return std::min(ToRadians(std::ceil(ToDegrees(angle - kAngleRounding))), kWidestAngle);
}

// To the next five degrees that leave ten to spare.
[[nodiscard]] inline float WithRoom(float angle)
{
    constexpr float kSpare = ToRadians(10.0f);
    return std::min(ToRadians(std::ceil(ToDegrees(angle + kSpare) / 5.0f) * 5.0f), kWidestAngle);
}
