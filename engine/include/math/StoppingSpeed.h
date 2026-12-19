#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

// The fastest that what slows by `deceleration` a second may go for the next `dt` and still stop within
// `room`, at that rate to the last step. All per second and in one unit.
[[nodiscard]] inline float StoppingSpeed(float room, float deceleration, float dt)
{
    if (!(room > 0.0f) || !std::isfinite(room))
        return std::max(room, 0.0f);
    const float half = 0.5f * dt;
    return std::min(room / dt, 2.0f * room / (half + std::sqrt(half * half + 2.0f * room / deceleration)));
}

// The speed for the next `dt` of what goes at `speed` and would go at `wanted`: it changes by no more than
// `acceleration` a second, and stops within the room it has `behind` it, below zero, and `ahead`.
[[nodiscard]] inline float SpeedWithinRoom(float speed, float wanted, float behind, float ahead, float acceleration,
                                           float dt)
{
    const float change = acceleration * dt;
    return std::clamp(std::clamp(wanted, speed - change, speed + change), -StoppingSpeed(behind, acceleration, dt),
                      StoppingSpeed(ahead, acceleration, dt));
}

// Takes `value` toward `target` at no more than `most`, by the same rule, and leaves it there at rest.
inline void StepToStopAt(float& value, float& speed, float target, float most, float acceleration, float dt)
{
    constexpr float kEndless = std::numeric_limits<float>::infinity();
    const float left = target - value;
    speed = left < 0.0f ? SpeedWithinRoom(speed, -most, -left, kEndless, acceleration, dt)
                        : SpeedWithinRoom(speed, most, kEndless, left, acceleration, dt);
    value += speed * dt;
}
