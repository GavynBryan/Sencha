#pragma once

#include <math/Quat.h>

#include <algorithm>
#include <cmath>

// The shortest turn of a shape whose long axis is +Y onto the unit `up`, which leaves its +Y end up. Onto -Y it
// is half a turn about X.
[[nodiscard]] inline Quatf UprightAlong(const Vec3d& up)
{
    const Vec3d axis = Vec3d::Up().Cross(up);
    const float cosine = std::clamp(Vec3d::Up().Dot(up), -1.0f, 1.0f);
    if (axis.SqrMagnitude() > 1.0e-8f)
        return Quatf::FromAxisAngle(axis.Normalized(), std::acos(cosine));
    return cosine > 0.0f ? Quatf::Identity() : Quatf{ 1.0f, 0.0f, 0.0f, 0.0f };
}
