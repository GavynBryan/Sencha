#include <controller/AimQueries.h>

#include <math/IsFinite.h>
#include <math/geometry/3d/FacingRotation.h>

#include <algorithm>
#include <cmath>

std::optional<Vec3d> AimQueries::TurnedToward(Vec3d from, Vec3d toward, float share) const
{
    if (!IsFinite(from) || !IsFinite(toward) || !std::isfinite(share) || from.SqrMagnitude() == 0.0f || toward.SqrMagnitude() == 0.0f)
        return std::nullopt;
    return ::TurnedToward(from.Normalized(), toward.Normalized(), std::clamp(share, 0.0f, 1.0f));
}
