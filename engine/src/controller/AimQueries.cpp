#include <controller/AimQueries.h>

#include <math/IsFinite.h>

std::optional<Vec3d> AimQueries::TurnedToward(Vec3d from, Vec3d toward, float share) const
{
    if (!IsFinite(from) || !IsFinite(toward) || from.SqrMagnitude() == 0.0f || toward.SqrMagnitude() == 0.0f)
        return std::nullopt;
    const Vec3d goal = toward.Normalized();
    const Vec3d between = from.Normalized() * (1.0f - share) + goal * share;
    constexpr float kOpposite = 1.0e-6f; // no one way round
    return between.SqrMagnitude() > kOpposite ? between.Normalized() : goal;
}
