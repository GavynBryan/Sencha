#include <gtest/gtest.h>

#include <math/geometry/3d/CubicSpline.h>

#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
constexpr float kPi = std::numbers::pi_v<float>;

// Four knots round a circle on the level, climbing `rise` metres in all.
std::vector<SplineKnot> RoundACircle(float radius, float rise = 0.0f)
{
    const float handle = radius * 0.55228475f;
    std::vector<SplineKnot> knots;
    for (int quarter = 0; quarter < 4; ++quarter)
    {
        const float angle = static_cast<float>(quarter) * kPi * 0.5f;
        const Vec3d along(-std::sin(angle) * handle, 0.0f, std::cos(angle) * handle);
        knots.push_back({ .Position = Vec3d(std::cos(angle) * radius, rise * static_cast<float>(quarter) / 4.0f,
                                            std::sin(angle) * radius),
                          .Arrive = -along,
                          .Leave = along });
    }
    return knots;
}

void ExpectFrame(const SplinePoint& point)
{
    EXPECT_NEAR(point.Direction.Magnitude(), 1.0f, 1e-4f);
    EXPECT_NEAR(point.Up.Magnitude(), 1.0f, 1e-4f);
    EXPECT_NEAR(point.Direction.Dot(point.Up), 0.0f, 1e-4f);
}

// The most one step of `step` metres turns its up, in degrees.
float MostTurnOfUp(const CubicSpline& spline, double step)
{
    float most = 0.0f;
    const double end = spline.Length() + (spline.IsClosed() ? step : 0.0);
    for (double at = step; at < end; at += step)
    {
        ExpectFrame(spline.At(at));
        const float cosine = spline.At(at).Up.Dot(spline.At(at - step).Up);
        most = std::max(most, std::acos(std::min(cosine, 1.0f)) * 180.0f / kPi);
    }
    return most;
}
} // namespace

TEST(CubicSpline, KnotsWithoutHandlesAreJoinedByStraightLines)
{
    const std::array<SplineKnot, 3> knots{ { { .Position = Vec3d(0, 0, 0) },
                                             { .Position = Vec3d(0, 0, -6) },
                                             { .Position = Vec3d(8, 0, -6) } } };
    const CubicSpline spline(knots, false);
    EXPECT_NEAR(spline.Length(), 14.0, 1e-4);
    EXPECT_NEAR(spline.DistanceOfKnot(1), 6.0, 1e-4);
    EXPECT_NEAR(spline.DistanceOfKnot(2), 14.0, 1e-4);
    EXPECT_LT(Vec3d::Distance(spline.At(3.0).Position, Vec3d(0, 0, -3)), 1e-4f);
    EXPECT_LT(Vec3d::Distance(spline.At(10.0).Position, Vec3d(4, 0, -6)), 1e-4f);
    EXPECT_LT(Vec3d::Distance(spline.At(6.5).Direction, Vec3d(1, 0, 0)), 1e-4f);
    EXPECT_LT(Vec3d::Distance(spline.At(6.5).Up, Vec3d::Up()), 1e-4f);
}

TEST(CubicSpline, AMetreAlongItIsAMetreWhereverItIs)
{
    const std::array<SplineKnot, 3> knots{ { { .Position = Vec3d(0, 0, 0), .Leave = Vec3d(0, 0, -1) },
                                             { .Position = Vec3d(10, 2, -5), .Arrive = Vec3d(-9, 0, 0), .Leave = Vec3d(3, 0, 0) },
                                             { .Position = Vec3d(14, 0, -20), .Arrive = Vec3d(0, 5, 2) } } };
    const CubicSpline spline(knots, false);
    constexpr double step = 0.05;
    for (double at = step; at < spline.Length(); at += step)
        ASSERT_NEAR(Vec3d::Distance(spline.At(at).Position, spline.At(at - step).Position), step, step * 0.01) << at;
}

TEST(CubicSpline, AClosedOneGoesRoundWithNoSeam)
{
    const CubicSpline circle(RoundACircle(10.0f), true);
    EXPECT_NEAR(circle.Length(), 20.0 * std::numbers::pi, 0.03);
    EXPECT_LT(Vec3d::Distance(circle.At(5.0).Position, circle.At(5.0 + 3.0 * circle.Length()).Position), 1e-3f);
    EXPECT_LT(Vec3d::Distance(circle.At(-5.0).Position, circle.At(circle.Length() - 5.0).Position), 1e-3f);
    EXPECT_LT(MostTurnOfUp(circle, 0.1), 0.1f) << "level all the way round";
}

TEST(CubicSpline, AClosedOneIsLevelOnBothSidesOfACornerWhereItCloses)
{
    const std::array<SplineKnot, 3> knots{ { { .Position = Vec3d(0, 0, 0) },
                                             { .Position = Vec3d(10, 6, 0) },
                                             { .Position = Vec3d(0, 0, 10) } } };
    const CubicSpline uneven(knots, true);
    for (const double past : { -0.001, 0.001 })
    {
        const SplinePoint point = uneven.At(past);
        EXPECT_NEAR(point.Direction.Cross(point.Up).Y, 0.0f, 1e-3f) << past;
        EXPECT_GT(point.Up.Y, 0.0f) << past;
    }
}

TEST(CubicSpline, ARampThatDoublesBackStaysTheRightWayUp)
{
    const std::array<SplineKnot, 4> knots{ { { .Position = Vec3d(0, 0, 0) },
                                             { .Position = Vec3d(10, 3, 0) },
                                             { .Position = Vec3d(0, 6, 0) },
                                             { .Position = Vec3d(-10, 6, 0) } } };
    const CubicSpline ramp(knots, false);
    for (double at = 0.0; at < ramp.Length(); at += 0.25)
        EXPECT_GT(ramp.At(at).Up.Y, 0.9f) << at;
}

TEST(CubicSpline, AnOpenOneStopsAtItsEnds)
{
    const std::vector<SplineKnot> knots = RoundACircle(10.0f);
    const CubicSpline arc(knots, false);
    EXPECT_LT(Vec3d::Distance(arc.At(-3.0).Position, knots.front().Position), 1e-4f);
    EXPECT_LT(Vec3d::Distance(arc.At(arc.Length() + 3.0).Position, knots.back().Position), 1e-4f);
}

TEST(CubicSpline, OneThatClimbsAsItTurnsStaysLevelSideToSide)
{
    const CubicSpline climb(RoundACircle(10.0f, 12.0f), true);
    for (double at = 0.0; at < climb.Length(); at += 0.5)
    {
        const SplinePoint point = climb.At(at);
        EXPECT_LT(std::abs(point.Direction.Cross(point.Up).Y), 0.06f) << at;
    }
}

TEST(CubicSpline, ItRollsAsItsKnotsSayAndBackRoundWithoutAJump)
{
    std::vector<SplineKnot> knots = RoundACircle(10.0f);
    knots[1].RollDegrees = 90.0f;
    knots[2].RollDegrees = 180.0f;
    knots[3].RollDegrees = 270.0f;
    const CubicSpline screw(knots, true);
    EXPECT_LT(screw.At(screw.DistanceOfKnot(2)).Up.Y, -0.999f);
    const SplinePoint quarter = screw.At(screw.DistanceOfKnot(1));
    EXPECT_GT(quarter.Up.Dot(quarter.Direction.Cross(Vec3d::Up())), 0.999f) << "clockwise, seen along it";
    EXPECT_LT(MostTurnOfUp(screw, 0.1), 1.5f);
}

TEST(CubicSpline, AWholeTurnBetweenTwoKnotsIsTurned)
{
    const std::array<SplineKnot, 2> knots{ { {}, { .Position = Vec3d(0, 0, -10), .RollDegrees = 360.0f } } };
    const CubicSpline screw(knots, false);
    EXPECT_LT(screw.At(5.0).Up.Y, -0.999f);
    EXPECT_GT(screw.At(10.0).Up.Y, 0.999f);
}

TEST(CubicSpline, AsManyTurnsAsAreAskedForAreTurned)
{
    const std::array<SplineKnot, 2> knots{ { {}, { .Position = Vec3d(0, 0, -10), .RollDegrees = 7200.0f } } };
    const CubicSpline screw(knots, false);
    double turned = 0.0;
    for (double at = 0.002; at < screw.Length(); at += 0.002)
    {
        const Vec3d before = screw.At(at - 0.002).Up;
        const Vec3d after = screw.At(at).Up;
        turned += std::atan2(screw.At(at).Direction.Dot(before.Cross(after)), before.Dot(after));
    }
    EXPECT_NEAR(turned * 180.0 / std::numbers::pi, 7200.0, 1.0);
}

// Whichever way the loop faces, rounding has no say in how it turns.
TEST(CubicSpline, AVerticalLoopKeepsItsUpToTheInside)
{
    for (float yaw = 0.0f; yaw < 3.0f; yaw += 0.1f)
    {
        std::vector<SplineKnot> loop = RoundACircle(5.0f);
        const auto stood = [yaw](const Vec3d& flat) {
            return Vec3d(flat.Z * std::cos(yaw), -flat.X, flat.Z * std::sin(yaw));
        };
        for (SplineKnot& knot : loop)
            knot = { .Position = stood(knot.Position), .Arrive = stood(knot.Arrive), .Leave = stood(knot.Leave) };
        const CubicSpline spline(loop, true);
        for (double at = 0.0; at < spline.Length(); at += 0.5)
        {
            const SplinePoint point = spline.At(at);
            ASSERT_GT(point.Up.Dot(-point.Position.Normalized()), 0.99f) << "yaw " << yaw << " at " << at;
        }
    }
}

TEST(CubicSpline, AMetreIsAMetreWhereItsHandlesAreFarTooShort)
{
    const std::array<SplineKnot, 2> knots{ { { .Leave = Vec3d(0, 0, -0.01f) },
                                             { .Position = Vec3d(0, 0, -1000), .Arrive = Vec3d(0, 0, 0.01f) } } };
    const CubicSpline line(knots, false);
    for (const double at : { 0.02, 0.5, 30.0, 500.0, 999.9 })
        EXPECT_NEAR(-line.At(at).Position.Z, at, 0.002);
}

TEST(CubicSpline, TwoKnotsOnOnePlaceTurnItThereAtOnce)
{
    const std::array<SplineKnot, 4> knots{ { {},
                                             { .Position = Vec3d(0, 0, -5) },
                                             { .Position = Vec3d(0, 0, -5), .RollDegrees = 90.0f },
                                             { .Position = Vec3d(0, 0, -10), .RollDegrees = 90.0f } } };
    const CubicSpline line(knots, false);
    EXPECT_GT(line.At(4.99).Up.Y, 0.999f);
    EXPECT_GT(line.At(5.01).Up.X, 0.999f);
}

TEST(CubicSpline, GoingStraightUpItKeepsTheUpItCameWith)
{
    const std::array<SplineKnot, 3> knots{ { { .Position = Vec3d(0, 0, 0), .Leave = Vec3d(0, 0, -5) },
                                             { .Position = Vec3d(0, 10, -10), .Arrive = Vec3d(0, -5, 0), .Leave = Vec3d(0, 5, 0) },
                                             { .Position = Vec3d(0, 20, -10), .Arrive = Vec3d(0, -3, 0) } } };
    const CubicSpline climb(knots, false);
    EXPECT_LT(MostTurnOfUp(climb, 0.1), 3.0f);
    EXPECT_LT(Vec3d::Distance(climb.At(climb.Length()).Up, Vec3d(0, 0, 1)), 1e-3f);
}

TEST(CubicSpline, KnotsOnOnePlaceAddNothing)
{
    const Vec3d place(3, 4, 5);
    const std::array<SplineKnot, 2> same{ { { .Position = place }, { .Position = place } } };
    for (const bool closed : { false, true })
    {
        const CubicSpline nowhere(same, closed);
        EXPECT_EQ(nowhere.Length(), 0.0);
        EXPECT_EQ(nowhere.At(7.0).Position, place);
        ExpectFrame(nowhere.At(7.0));
    }
    const std::array<SplineKnot, 3> doubled{ { {}, {}, { .Position = Vec3d(0, 0, -4) } } };
    const CubicSpline line(doubled, false);
    EXPECT_NEAR(line.Length(), 4.0, 1e-4);
    EXPECT_EQ(line.DistanceOfKnot(1), 0.0);
    ExpectFrame(line.At(0.0));
    EXPECT_EQ(CubicSpline({}, true).Length(), 0.0);
}

TEST(CubicSpline, KilometresAreMeasuredAsFinelyAsMetres)
{
    const CubicSpline ring(RoundACircle(2000.0f), true);
    constexpr double step = 0.5;
    for (double at = 9000.0; at < 9100.0; at += step)
        ASSERT_NEAR(Vec3d::Distance(ring.At(at + step).Position, ring.At(at).Position), step, 0.005) << at;
}

TEST(CubicSpline, AtTheEdgeOfItsReachItIsStillMeasuredAndPastItIsRefused)
{
    constexpr float kFar = kSplineKnotReach;
    const std::array<SplineKnot, 3> knots{ SplineKnot{ .Position = Vec3d(-kFar, -kFar, kFar), .Leave = Vec3d(kFar, kFar, kFar) },
                                           SplineKnot{ .Position = Vec3d(kFar, kFar, -kFar), .Arrive = Vec3d(-kFar, kFar, 0.0f),
                                                       .Leave = Vec3d(kFar, -kFar, kFar), .RollDegrees = -kFar },
                                           SplineKnot{ .Position = Vec3d(kFar, kFar, kFar), .RollDegrees = kFar } };
    for (const SplineKnot& knot : knots)
        EXPECT_TRUE(IsWithinReach(knot));
    for (const bool closed : { false, true })
    {
        const CubicSpline curve(knots, closed);
        ASSERT_TRUE(std::isfinite(curve.Length()));
        for (int step = 0; step <= 100; ++step)
        {
            const SplinePoint point = curve.At(curve.Length() * step / 100.0);
            EXPECT_TRUE(std::isfinite(point.Position.Magnitude()));
            EXPECT_NEAR(point.Direction.Magnitude(), 1.0f, 1e-3f);
            EXPECT_NEAR(point.Up.Magnitude(), 1.0f, 1e-3f);
        }
    }
    const float past = std::nextafter(kFar, 2.0f * kFar);
    for (const float value : { past, -past, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
    {
        EXPECT_FALSE(IsWithinReach({ .Position = Vec3d(0.0f, value, 0.0f) }));
        EXPECT_FALSE(IsWithinReach({ .Arrive = Vec3d(value, 0.0f, 0.0f) }));
        EXPECT_FALSE(IsWithinReach({ .Leave = Vec3d(0.0f, 0.0f, value) }));
        EXPECT_FALSE(IsWithinReach({ .RollDegrees = value }));
    }
}

TEST(CubicSpline, WhereItPassesNearestIsFoundToAFractionOfAMillimetre)
{
    for (const bool closed : { false, true })
    {
        const CubicSpline curve(RoundACircle(20.0f, 6.0f), closed);
        for (double distance = 0.0; distance < curve.Length(); distance += 0.37)
        {
            const SplinePoint at = curve.At(distance);
            EXPECT_NEAR(curve.DistanceNearest(at.Position), distance, 2e-4);
            EXPECT_NEAR(curve.DistanceNearest(at.Position + at.Up * 3.0f), distance, 2e-4) << "from beside it";
        }
    }
}

TEST(CubicSpline, NearestPastAnEndIsThatEndAndAtACornerTheCorner)
{
    const std::vector<SplineKnot> bent{ {}, { .Position = Vec3d(0, 0, -10) }, { .Position = Vec3d(10, 0, -10) } };
    const CubicSpline curve(bent, false);
    EXPECT_EQ(curve.DistanceNearest(Vec3d(1, 0, 5)), 0.0);
    EXPECT_NEAR(curve.DistanceNearest(Vec3d(-3, 0, -14)), 10.0, 1e-4);
    EXPECT_NEAR(curve.DistanceNearest(Vec3d(50, 0, -10)), 20.0, 1e-4);
    EXPECT_EQ(CubicSpline().DistanceNearest(Vec3d::One()), 0.0);
}

TEST(CubicSpline, WhereItCrossesItselfTheFirstTimeThereIsTaken)
{
    const std::vector<SplineKnot> crossing{ { .Position = Vec3d(-10, 0, 0) }, { .Position = Vec3d(10, 0, 0) },
                                            { .Position = Vec3d(0, 0, 10) }, { .Position = Vec3d(0, 0, -10) } };
    EXPECT_NEAR(CubicSpline(crossing, false).DistanceNearest(Vec3d::Zero()), 10.0, 1e-3);
}
