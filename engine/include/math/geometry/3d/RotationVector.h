#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <cmath>

// A turn as its axis times its angle in radians, the short way round.
[[nodiscard]] inline Vec3d RotationVectorOf(const Quatf& turn)
{
    const Quatf near = turn.W < 0.0f ? -turn : turn;
    const Vec3d axis(near.X, near.Y, near.Z);
    const float sine = axis.Magnitude();
    return sine > 1.0e-9f ? axis * (2.0f * std::atan2(sine, near.W) / sine) : Vec3d::Zero();
}

[[nodiscard]] inline Quatf TurnOfRotationVector(const Vec3d& vector)
{
    const float angle = vector.Magnitude();
    return angle > 1.0e-9f ? Quatf::FromAxisAngle(vector / angle, angle) : Quatf::Identity();
}
