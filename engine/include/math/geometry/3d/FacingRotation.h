#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// The rotation that turns forward onto a unit `direction`. Direction alone
// does not fix roll, so the roll is whichever the shortest arc gives.
[[nodiscard]] inline Quatf FacingRotation(const Vec3d& direction)
{
    const Vec3d forward = Vec3d::Forward();
    const float cosine = std::clamp(forward.Dot(direction), -1.0f, 1.0f);
    const Vec3d axis = forward.Cross(direction);
    if (axis.SqrMagnitude() > 1.0e-8f)
        return Quatf::FromAxisAngle(axis.Normalized(), std::acos(cosine));
    return cosine < 0.0f ? Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>) : Quatf::Identity();
}

// `current` turned by the shortest arc that takes its forward onto a unit
// `direction`, so the roll it already has is kept. An exact reversal turns half
// a turn about `current`'s up.
[[nodiscard]] inline Quatf TurnFacingToward(const Quatf& current, const Vec3d& direction)
{
    const Vec3d forward = current.RotateVector(Vec3d::Forward());
    const float cosine = std::clamp(forward.Dot(direction), -1.0f, 1.0f);
    const Vec3d axis = forward.Cross(direction);
    if (axis.SqrMagnitude() > 1.0e-8f)
        return (Quatf::FromAxisAngle(axis.Normalized(), std::atan2(axis.Magnitude(), cosine)) * current).Normalized();
    if (cosine < 0.0f)
        return (Quatf::FromAxisAngle(current.RotateVector(Vec3d::Up()), std::numbers::pi_v<float>) * current)
            .Normalized();
    return current;
}

// A unit `from` turned `share` of the angle to a unit `to`, the shorter way round.
[[nodiscard]] inline Vec3d TurnedToward(const Vec3d& from, const Vec3d& to, float share)
{
    const Quatf facing = FacingRotation(from);
    const Quatf turn = TurnFacingToward(facing, to) * facing.Conjugate();
    return Quatf::Slerp(Quatf::Identity(), turn, share).RotateVector(from).Normalized();
}
