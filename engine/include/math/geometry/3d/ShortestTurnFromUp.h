#pragma once

#include <math/Quat.h>

#include <cmath>

// Takes +Y onto the unit `direction`, and with it a shape whose long axis is +Y.
[[nodiscard]] inline Quatf ShortestTurnFromUp(const Vec3d& direction)
{
    const Vec3d axis = Vec3d::Up().Cross(direction);
    const float cosine = Vec3d::Up().Dot(direction);
    if (axis.SqrMagnitude() > 1.0e-8f)
        return Quatf::FromAxisAngle(axis.Normalized(), std::atan2(axis.Magnitude(), cosine));
    // Every half turn that ends upside down is as short, so one has to be chosen.
    constexpr Quatf halfTurnAboutX{ 1.0f, 0.0f, 0.0f, 0.0f };
    return cosine > 0.0f ? Quatf::Identity() : halfTurnAboutX;
}
