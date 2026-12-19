#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>

#include <cmath>

// A character's centre comes out of an opening in a floor at its plane, so its feet reach the rim once
// the centre has risen half its height. The allowance is what a tick's gravity takes off the top of the arc.
inline constexpr float kRimRiseAllowance = 0.05f;

[[nodiscard]] constexpr float RiseToReachRim(float characterHeight)
{
    return characterHeight * 0.5f + kRimRiseAllowance;
}

// Whether `rise` metres bring the feet of a character `characterHeight` tall up to the rim of `exit`.
// An exit that does not lie in a floor has no rim.
[[nodiscard]] inline bool RiseClearsRim(const ApertureFrame& exit, float rise, float characterHeight)
{
    return !ApertureFacesUp(exit, Vec3d::Up()) || rise >= RiseToReachRim(characterHeight);
}

// `velocity` with its speed along the unit vector `up` raised only as far as lifts a body `rise` metres
// against `downwardAcceleration`. A body already rising that fast, or with nothing pulling down, keeps it.
[[nodiscard]] inline Vec3d VelocityRisingAtLeast(const Vec3d& velocity, const Vec3d& up, float downwardAcceleration,
                                                 float rise)
{
    if (!(downwardAcceleration > 0.0f) || !(rise > 0.0f) || !std::isfinite(rise))
        return velocity;
    const float needed = std::sqrt(2.0f * downwardAcceleration * rise);
    const float rising = velocity.Dot(up);
    return rising < needed ? velocity + up * (needed - rising) : velocity;
}
