#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// The least turn that takes unit `from` onto unit `to`. An exact reversal turns about unit `reversal`, as every way
// round is then as short.
[[nodiscard]] inline Quatf ShortestTurn(const Vec3d& from, const Vec3d& to, const Vec3d& reversal)
{
    const float cosine = std::clamp(from.Dot(to), -1.0f, 1.0f);
    const Vec3d axis = from.Cross(to);
    if (axis.SqrMagnitude() > 1.0e-8f)
        return Quatf::FromAxisAngle(axis.Normalized(), std::atan2(axis.Magnitude(), cosine));
    return cosine < 0.0f ? Quatf::FromAxisAngle(reversal, std::numbers::pi_v<float>) : Quatf::Identity();
}
