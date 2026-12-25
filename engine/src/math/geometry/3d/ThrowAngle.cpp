#include <math/geometry/3d/ThrowAngle.h>

#include <cassert>
#include <cmath>
#include <numbers>

namespace
{
    // As far as it can go towards something `rise` up over `level`: halfway between straight up and the way there.
    ThrowAngle LongestThrow(float level, float rise, float speed, float gravity)
    {
        const float straightUp = std::copysign(std::numbers::pi_v<float> / 2.0f, gravity);
        const float pitch = (straightUp + std::atan2(rise, level)) / 2.0f;
        return { .Pitch = pitch, .Seconds = speed / (gravity * std::sin(pitch)) };
    }
}

ThrowAngle ThrowAngleTo(float level, float rise, float speed, float gravity)
{
    assert(speed > 0.0f);
    // The times it passes the point solve gravity^2/4 t^4 - middle t^2 + distance^2 = 0; the sooner is the flatter throw.
    const float distanceSquared = level * level + rise * rise;
    const float middle = speed * speed - gravity * rise;
    const float reach = middle * middle - gravity * gravity * distanceSquared;
    if (reach < 0.0f)
        return LongestThrow(level, rise, speed, gravity);
    const float secondsSquared = 2.0f * distanceSquared / (middle + std::sqrt(reach));
    return { .Pitch = std::atan2(rise + 0.5f * gravity * secondsSquared, level), .Seconds = std::sqrt(secondsSquared) };
}
