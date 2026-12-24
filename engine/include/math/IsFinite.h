#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <cmath>

[[nodiscard]] inline bool IsFinite(const Vec2d& value)
{
    return std::isfinite(value.X) && std::isfinite(value.Y);
}

[[nodiscard]] inline bool IsFinite(const Vec3d& value)
{
    return std::isfinite(value.X) && std::isfinite(value.Y) && std::isfinite(value.Z);
}

[[nodiscard]] inline bool IsFinite(const Quatf& value)
{
    return std::isfinite(value.X) && std::isfinite(value.Y) && std::isfinite(value.Z) && std::isfinite(value.W);
}
