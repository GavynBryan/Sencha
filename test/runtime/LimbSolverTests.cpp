// Two bones to a point and a chain to face one, held to their joints' ranges (docs/gameplay/anatomy.md, "Limbs").

#include <anim/LimbSolver.h>
#include <math/geometry/3d/RotationVector.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace
{
// A leg that hangs straight down in the bind pose, each bone half a metre, and bends its knee back.
struct Leg
{
    LimbBone Thigh{ .At = Vec3d(0.0f, 1.0f, 0.0f), .Turned = {}, .Held = {}, .Rest = {},
                    .Range = { .Kind = JointRangeKind::Cone, .Axis = -Vec3d::Up(), .MinTurn = -0.6f, .MaxTurn = 0.6f,
                               .Swing = 1.8f, .SwingAcross = 0.7f, .Toward = Vec3d::Forward() } };
    LimbBone Shin{ .At = Vec3d(0.0f, 0.5f, 0.0f), .Turned = {}, .Held = {}, .Rest = {},
                   .Range = { .Kind = JointRangeKind::Hinge, .Axis = Vec3d::Right(), .MinTurn = -2.4f, .MaxTurn = 0.0f } };
    Vec3d Ankle = Vec3d::Zero();

    // As a clip would have it: the thigh swung forward and the knee bent.
    void Pose(float swing, float knee, float splay = 0.0f)
    {
        Thigh.Turned = Quatf::FromAxisAngle(Vec3d::Forward(), splay) * Quatf::FromAxisAngle(Vec3d::Right(), swing);
        Shin.Held = Thigh.Turned;
        Shin.Turned = Thigh.Turned * Quatf::FromAxisAngle(Vec3d::Right(), knee);
        Shin.At = Thigh.At + Thigh.Turned.RotateVector(Vec3d(0.0f, -0.5f, 0.0f));
        Ankle = Shin.At + Shin.Turned.RotateVector(Vec3d(0.0f, -0.5f, 0.0f));
    }
};

struct PosedLeg
{
    Vec3d Knee;
    Vec3d Ankle;
};

PosedLeg AsPosed(const Leg& leg, const LimbReach& reach)
{
    const Vec3d knee = leg.Thigh.At + reach.Upper.RotateVector(Vec3d(0.0f, -0.5f, 0.0f));
    return { knee, knee + reach.Lower.RotateVector(Vec3d(0.0f, -0.5f, 0.0f)) };
}

void ExpectWithin(const LimbBone& bone, const Quatf& held, const Quatf& turned)
{
    constexpr float kSlack = 2.0e-3f;
    const Quatf turn = (held * bone.Rest).Conjugate() * turned;
    const float twist = TwistAbout(turn, bone.Range.Axis);
    EXPECT_GE(twist, bone.Range.MinTurn - kSlack);
    EXPECT_LE(twist, bone.Range.MaxTurn + kSlack);
    const Vec3d toward = bone.Range.Kind == JointRangeKind::Cone ? bone.Range.Toward : PlainTowardOf(bone.Range.Axis);
    const AxisLean lean = LeanOf(turn, bone.Range.Axis, toward);
    EXPECT_LE(lean.Angle, (bone.Range.Kind == JointRangeKind::Cone ? MostLean(SwingLimitOf(bone.Range), lean.Way) : 0.0f)
                              + kSlack);
}

void ExpectLegWithin(const Leg& leg, const LimbReach& reach)
{
    ExpectWithin(leg.Thigh, leg.Thigh.Held, reach.Upper);
    ExpectWithin(leg.Shin, reach.Upper * leg.Thigh.Turned.Conjugate() * leg.Shin.Held, reach.Lower);
}
} // namespace

TEST(LimbSolver, ReachesAPointInThePlaneTheClipBendsIn)
{
    Leg leg;
    leg.Pose(0.7f, -1.0f, 0.2f);
    const Vec3d plane = (leg.Shin.At - leg.Thigh.At).Cross(leg.Ankle - leg.Shin.At).Normalized();
    // Points in that plane, so nothing should leave it.
    for (const Vec3d& step : { Vec3d(0.0f, 0.15f, 0.0f), Vec3d(0.0f, -0.05f, -0.1f), Vec3d(0.0f, 0.3f, 0.05f) })
    {
        const Vec3d goal = leg.Ankle + step - plane * step.Dot(plane);
        const LimbReach reach = ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, goal);
        const PosedLeg posed = AsPosed(leg, reach);
        EXPECT_LT((posed.Ankle - goal).Magnitude(), 1e-3f);
        EXPECT_LT(reach.Short, 1e-3f);
        const Vec3d bent = (posed.Knee - leg.Thigh.At).Cross(posed.Ankle - posed.Knee).Normalized();
        EXPECT_GT(bent.Dot(plane), 0.9999f);
        ExpectLegWithin(leg, reach);
    }
}

TEST(LimbSolver, WhereTheClipAlreadyHasItNothingMoves)
{
    Leg leg;
    for (const float knee : { -0.02f, -0.4f, -1.5f })
    {
        leg.Pose(0.4f, knee, 0.1f);
        const LimbReach reach = ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, leg.Ankle);
        EXPECT_LT(RotationVectorOf(leg.Thigh.Turned.Conjugate() * reach.Upper).Magnitude(), 2e-3f);
        EXPECT_LT(RotationVectorOf(leg.Shin.Turned.Conjugate() * reach.Lower).Magnitude(), 2e-3f);
    }
}

TEST(LimbSolver, AStraightLegBendsAboutItsKneesOwnPin)
{
    Leg leg;
    const Vec3d goal(0.0f, 0.2f, 0.0f);
    const LimbReach reach = ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, goal);
    const PosedLeg posed = AsPosed(leg, reach);
    EXPECT_LT((posed.Ankle - goal).Magnitude(), 1e-3f);
    EXPECT_LT(posed.Knee.Z, -0.2f) << "forward, as the hinge says a knee goes";
    ExpectLegWithin(leg, reach);
}

TEST(LimbSolver, AnArmOfTwoConesBendsAsTheClipDoesAndStraightTheWayItsConeIsWidest)
{
    Leg arm;
    arm.Shin.Range = { .Kind = JointRangeKind::Cone, .Axis = -Vec3d::Up(), .MinTurn = -0.5f, .MaxTurn = 0.5f,
                       .Swing = 2.2f, .SwingAcross = 1.0f, .Toward = Vec3d::Right() };
    const Vec3d goal(0.0f, 0.2f, 0.0f);
    const LimbReach straight = ReachWithTwoBones(arm.Thigh, arm.Shin, arm.Ankle, goal);
    EXPECT_LT(straight.Short, 1e-3f);
    const PosedLeg posed = AsPosed(arm, straight);
    EXPECT_LT(posed.Knee.X, -0.2f) << "so that the lower bone leans to its right";
    ExpectLegWithin(arm, straight);
}

TEST(LimbSolver, OutOfReachItPointsThereStraightAndSaysHowFarShort)
{
    Leg leg;
    leg.Pose(0.4f, -0.8f);
    const Vec3d goal = leg.Thigh.At + Vec3d(0.0f, -1.3f, -0.4f);
    const LimbReach reach = ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, goal);
    EXPECT_NEAR(reach.Short, (goal - leg.Thigh.At).Magnitude() - 1.0f, 1e-3f);
    const PosedLeg posed = AsPosed(leg, reach);
    EXPECT_GT((posed.Ankle - leg.Thigh.At).Normalized().Dot((goal - leg.Thigh.At).Normalized()), 0.9999f);
    ExpectLegWithin(leg, reach);
}

TEST(LimbSolver, NeverLeavesTheRangesWhereverItIsAsked)
{
    Leg leg;
    for (const float knee : { -0.3f, -1.4f })
    {
        leg.Pose(0.5f, knee, 0.15f);
        for (float x = -1.2f; x <= 1.2f; x += 0.3f)
            for (float y = -0.4f; y <= 2.0f; y += 0.3f)
                for (float z = -1.2f; z <= 1.2f; z += 0.3f)
                {
                    const Vec3d goal(x, y, z);
                    const LimbReach reach = ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, goal);
                    ExpectLegWithin(leg, reach);
                    EXPECT_NEAR(reach.Short, (AsPosed(leg, reach).Ankle - goal).Magnitude(), 1e-3f);
                }
    }
}

TEST(LimbSolver, AClipPastARangeIsPulledIntoIt)
{
    Leg leg;
    leg.Pose(2.4f, -2.8f, 1.0f);
    ExpectLegWithin(leg, ReachWithTwoBones(leg.Thigh, leg.Shin, leg.Ankle, leg.Ankle));
}

namespace
{
std::vector<LimbBone> Neck(std::vector<float> swings)
{
    std::vector<LimbBone> neck;
    for (const float swing : swings)
        neck.push_back({ .At = Vec3d(0.0f, static_cast<float>(neck.size()), 0.0f), .Turned = {}, .Held = {}, .Rest = {},
                         .Range = { .Kind = JointRangeKind::Cone, .Axis = Vec3d::Up(), .MinTurn = -swing,
                                    .MaxTurn = swing, .Swing = swing, .SwingAcross = swing } });
    return neck;
}

Vec3d Aside(float radians)
{
    return Quatf::FromAxisAngle(Vec3d::Up(), radians).RotateVector(Vec3d::Forward());
}
} // namespace

TEST(LimbSolver, ALookIsSharedEvenlyAlongTheChain)
{
    const std::vector<LimbBone> neck = Neck({ 1.0f, 1.0f, 1.0f });
    std::array<Quatf, 3> turned;
    EXPECT_NEAR(TurnChainToFace(neck, Vec3d::Forward(), Aside(0.9f), Vec3d::Up(), turned), 0.0f, 2e-3f);
    EXPECT_NEAR(TwistAbout(turned[0], Vec3d::Up()), 0.3f, 1e-2f);
    EXPECT_NEAR(TwistAbout(turned[1], Vec3d::Up()), 0.6f, 1e-2f);
    EXPECT_NEAR(TwistAbout(turned[2], Vec3d::Up()), 0.9f, 1e-2f);
}

TEST(LimbSolver, WhatOneJointCannotTurnTheOthersDo)
{
    const std::vector<LimbBone> neck = Neck({ 0.1f, 0.2f, 1.2f });
    std::array<Quatf, 3> turned;
    EXPECT_NEAR(TurnChainToFace(neck, Vec3d::Forward(), Aside(1.3f), Vec3d::Up(), turned), 0.0f, 2e-3f);
    EXPECT_NEAR(TwistAbout(turned[0], Vec3d::Up()), 0.1f, 1e-2f);
}

TEST(LimbSolver, PastWhatTheChainCanTurnItStopsAtTheRimAndSaysHowMuchIsLeft)
{
    const std::vector<LimbBone> neck = Neck({ 0.3f, 0.5f });
    std::array<Quatf, 2> turned;
    for (const float aside : { 1.5f, -2.8f })
    {
        const float left = TurnChainToFace(neck, Vec3d::Forward(), Aside(aside), Vec3d::Up(), turned);
        EXPECT_NEAR(left, std::abs(aside) - 0.8f, 5e-3f);
        EXPECT_NEAR(TwistAbout(turned[1], Vec3d::Up()), std::copysign(0.8f, aside), 5e-3f);
        ExpectWithin(neck[0], neck[0].Held, turned[0]);
        ExpectWithin(neck[1], turned[0], turned[1]);
    }
}
