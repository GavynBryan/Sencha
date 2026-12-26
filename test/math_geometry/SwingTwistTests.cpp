#include <math/geometry/3d/SwingTwist.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;
constexpr SwingLimit kOval{ .Toward = 1.0f, .Across = 0.4f };
} // namespace

TEST(SwingTwist, TellsTheTwistAndTheLeanOfATurnApart)
{
    const Quatf twist = Quatf::FromAxisAngle(Vec3d::Up(), 0.7f);
    const Quatf lean = Quatf::FromAxisAngle(Vec3d::Right(), 0.4f);
    EXPECT_NEAR(TwistAbout(lean * twist, Vec3d::Up()), 0.7f, 1e-4f);
    const AxisLean leant = LeanOf(lean * twist, Vec3d::Up(), Vec3d::Right());
    EXPECT_NEAR(leant.Angle, 0.4f, 1e-4f);
    EXPECT_NEAR(std::abs(leant.Way), 0.5f * kHalfTurn, 1e-4f) << "about the way it is measured from, so square to it";
}

TEST(SwingTwist, ReadsTheSameTurnWrittenEitherWay)
{
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Right(), -2.5f);
    EXPECT_NEAR(TwistAbout(turn, Vec3d::Right()), -2.5f, 1e-4f);
    EXPECT_NEAR(TwistAbout(-turn, Vec3d::Right()), -2.5f, 1e-4f);
}

TEST(SwingTwist, ALeanPointsTheAxisWhereATurnReadBackHasIt)
{
    for (const float angle : { 0.0f, 0.3f, 1.6f, 3.0f })
        for (const float way : { -2.0f, -0.4f, 0.0f, 1.0f, 3.0f })
        {
            const Vec3d pointed = Leant(Vec3d::Up(), Vec3d::Right(), { .Angle = angle, .Way = way });
            const Vec3d about = Vec3d::Up().Cross(Leant(Vec3d::Up(), Vec3d::Right(), { .Angle = 0.5f * kHalfTurn, .Way = way }));
            const Quatf turn = Quatf::FromAxisAngle(about, angle);
            EXPECT_LT((turn.RotateVector(Vec3d::Up()) - pointed).Magnitude(), 1e-4f);
            const AxisLean read = LeanOf(turn, Vec3d::Up(), Vec3d::Right());
            EXPECT_NEAR(read.Angle, angle, 1e-3f);
            if (angle > 0.0f)
            {
                EXPECT_NEAR(std::remainder(read.Way - way, 2.0f * kHalfTurn), 0.0f, 2e-3f);
            }
        }
}

TEST(SwingLimit, LetsAnAxisLeanItsWidthsAndBetweenThemInBetween)
{
    EXPECT_NEAR(MostLean(kOval, 0.0f), 1.0f, 1e-4f);
    EXPECT_NEAR(MostLean(kOval, kHalfTurn), 1.0f, 1e-4f);
    EXPECT_NEAR(MostLean(kOval, 0.5f * kHalfTurn), 0.4f, 1e-4f);
    EXPECT_NEAR(MostLean(kOval, -0.5f * kHalfTurn), 0.4f, 1e-4f);
    const float between = MostLean(kOval, 0.25f * kHalfTurn);
    EXPECT_GT(between, 0.4f);
    EXPECT_LT(between, 1.0f);
    for (const float way : { 0.0f, 0.7f, 2.0f })
        EXPECT_NEAR(MostLean({ .Toward = 0.8f, .Across = 0.8f }, way), 0.8f, 1e-4f) << "a round one is as wide every way";
}

TEST(SwingLimit, ItsRimIsAsFarAsItLetsAnAxisLean)
{
    for (const SwingLimit& limit : { kOval, SwingLimit{ .Toward = 0.2f, .Across = 2.8f }, SwingLimit{ .Toward = 3.1f, .Across = 3.1f } })
        for (float round = 0.0f; round < 6.0f; round += 0.37f)
        {
            const AxisLean rim = LeanOnRim(limit, round);
            EXPECT_NEAR(rim.Angle, MostLean(limit, rim.Way), 2e-3f) << limit.Toward << " " << round;
        }
}

TEST(SwingLimit, AWidthOfNothingLeavesTheOtherItsOwn)
{
    const SwingLimit flat{ .Toward = 1.0f, .Across = 0.0f };
    EXPECT_NEAR(MostLean(flat, 0.0f), 1.0f, 1e-3f);
    EXPECT_LT(MostLean(flat, 0.3f), 1e-2f);
    EXPECT_LT(MostLean({}, 0.0f), 1e-3f);
}

TEST(SwingLimit, TheLeastAcrossPutsALeanOnTheRim)
{
    const AxisLean lean{ .Angle = 0.6f, .Way = 1.0f };
    const float across = LeastAcross(1.0f, lean);
    EXPECT_NEAR(MostLean({ .Toward = 1.0f, .Across = across }, lean.Way), lean.Angle, 1e-4f);
    EXPECT_LT(across, 0.6f);
    EXPECT_FALSE(std::isfinite(LeastAcross(0.5f, { .Angle = 0.6f, .Way = 0.0f }))) << "no width across makes up for it";
}
