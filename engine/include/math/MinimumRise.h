#pragma once

#include <math/Vec.h>

#include <cmath>

// `velocity` with its speed along the unit vector `up` raised to what lifts a body `height` metres
// against `downwardAcceleration`. One already fast enough is returned unchanged, as is every
// velocity where nothing pulls down.
[[nodiscard]] inline Vec3d RaisedToRise(const Vec3d& velocity, const Vec3d& up, float downwardAcceleration,
                                        float height)
{
    if (!(downwardAcceleration > 0.0f) || !(height > 0.0f))
        return velocity;
    const float needed = std::sqrt(2.0f * downwardAcceleration * height);
    const float rising = velocity.Dot(up);
    return rising < needed ? velocity + up * (needed - rising) : velocity;
}
