#include <math/geometry/3d/JointRange.h>
#include <math/geometry/3d/RotationVector.h>

#include <gtest/gtest.h>

namespace
{
const JointRange kKnee{ .Kind = JointRangeKind::Hinge, .Axis = Vec3d::Right(), .MinTurn = -0.1f, .MaxTurn = 2.0f };
const JointRange kHip{ .Kind = JointRangeKind::Cone, .Axis = Vec3d::Up(), .MinTurn = -0.3f, .MaxTurn = 0.5f,
                       .Swing = 1.0f, .SwingAcross = 0.4f, .Toward = Vec3d::Right() };

float Apart(const Quatf& a, const Quatf& b)
{
    return RotationVectorOf(a.Conjugate() * b).Magnitude();
}
} // namespace

TEST(JointRange, ATurnItAllowsIsKeptAndAStiffOneAllowsNone)
{
    const Quatf bent = Quatf::FromAxisAngle(Vec3d::Right(), 1.2f);
    EXPECT_LT(Apart(WithinRange(kKnee, bent), bent), 1e-4f);
    const Quatf leant = Quatf::FromAxisAngle(Vec3d::Forward(), 0.8f) * Quatf::FromAxisAngle(Vec3d::Up(), 0.3f);
    EXPECT_EQ(WithinRange(kHip, leant), leant);
    EXPECT_EQ(WithinRange({}, bent), Quatf::Identity());
}

TEST(JointRange, AHingeTurnsAboutItsPinAloneAndStopsAtItsEnds)
{
    const Quatf aslant = Quatf::FromAxisAngle(Vec3d::Up(), 0.4f) * Quatf::FromAxisAngle(Vec3d::Right(), 3.0f);
    EXPECT_LT(Apart(WithinRange(kKnee, aslant), Quatf::FromAxisAngle(Vec3d::Right(), 2.0f)), 1e-4f);
    EXPECT_LT(Apart(WithinRange(kKnee, Quatf::FromAxisAngle(Vec3d::Right(), -1.0f)),
                    Quatf::FromAxisAngle(Vec3d::Right(), -0.1f)), 1e-4f);
}

TEST(JointRange, AConeHoldsTheLeanToItsRimOnTheSideItLeansAndTheTwistToItsEnds)
{
    for (const float way : { 0.0f, 0.8f, 1.57f, 3.0f, -2.0f })
        for (const float twist : { -2.0f, 0.2f, 1.5f })
        {
            const Vec3d about = Vec3d::Up().Cross(Leant(Vec3d::Up(), Vec3d::Right(), { .Angle = 1.0f, .Way = way }));
            const Quatf turn = Quatf::FromAxisAngle(about, 1.8f) * Quatf::FromAxisAngle(Vec3d::Up(), twist);
            const Quatf held = WithinRange(kHip, turn);
            const AxisLean lean = LeanOf(held, kHip.Axis, kHip.Toward);
            EXPECT_NEAR(std::remainder(lean.Way - way, 6.2831853f), 0.0f, 1e-3f);
            EXPECT_NEAR(lean.Angle, MostLean(SwingLimitOf(kHip), way), 1e-3f);
            EXPECT_NEAR(TwistAbout(held, kHip.Axis), std::clamp(twist, kHip.MinTurn, kHip.MaxTurn), 1e-3f);
        }
}

TEST(RotationVector, ATurnComesBackFromItTheShortWayRound)
{
    for (const float angle : { 0.0f, 1e-5f, 0.4f, 3.0f })
    {
        const Quatf turn = Quatf::FromAxisAngle(Vec3d(1.0f, -2.0f, 0.5f), angle);
        EXPECT_NEAR(RotationVectorOf(turn).Magnitude(), angle, 1e-5f);
        EXPECT_LT(Apart(TurnOfRotationVector(RotationVectorOf(-turn)), turn), 1e-4f);
    }
}
