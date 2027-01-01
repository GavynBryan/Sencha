#include <gtest/gtest.h>
#include <math/geometry/3d/CubicBezier.h>

namespace
{
const Vec3d kFrom(0.0f, 0.0f, 0.0f);
const Vec3d kBend(0.0f, 0.0f, -4.0f);
const Vec3d kTo(3.0f, 0.0f, -8.0f);

float ApartFrom(const Vec3d& a, const Vec3d& b)
{
    return (a - b).Magnitude();
}
} // namespace

TEST(CubicBezier, ABentCurveLeavesTowardsItsBendAndArrivesFromIt)
{
    const CubicBezier curve = CubicBezier::Bent(kFrom, kBend, kTo);
    EXPECT_LT(ApartFrom(curve.PointAt(0.0f), kFrom), 1e-6f);
    EXPECT_LT(ApartFrom(curve.PointAt(1.0f), kTo), 1e-5f);
    EXPECT_LT(ApartFrom(curve.VelocityAt(0.0f).Normalized(), (kBend - kFrom).Normalized()), 1e-5f);
    EXPECT_LT(ApartFrom(curve.VelocityAt(1.0f).Normalized(), (kTo - kBend).Normalized()), 1e-5f);
}

TEST(CubicBezier, ItIsStraightWhereItsBendIsOnTheLine)
{
    const CubicBezier curve = CubicBezier::Bent(kFrom, kTo * 0.4f, kTo);
    for (const float t : { 0.1f, 0.5f, 0.9f })
        EXPECT_LT(curve.PointAt(t).Cross(kTo.Normalized()).Magnitude(), 1e-5f) << t;
}

TEST(CubicBezier, ItsVelocityIsHowFastItsPointMoves)
{
    const CubicBezier curve{ .P0 = kFrom, .P1 = kBend, .P2 = Vec3d(5.0f, 2.0f, 1.0f), .P3 = kTo };
    constexpr float h = 1e-2f;
    for (const float t : { 0.2f, 0.5f, 0.8f })
        EXPECT_LT(ApartFrom((curve.PointAt(t + h) - curve.PointAt(t - h)) * (0.5f / h), curve.VelocityAt(t)), 1e-2f) << t;
}
