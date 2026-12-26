// What a joint's friction does (docs/physics/rigid-bodies.md, "Joints").

#include "BodyTrace.h"
#include "JointScene.h"

#include <math/geometry/3d/SwingTwist.h>
#include <physics/JointFaults.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
using namespace JointScene;

constexpr JointEnd kWorld = JointEnd::World();
constexpr float kFree = std::numbers::pi_v<float>;
const Vec3d kForward(0.0f, 0.0f, -1.0f);

// A lamp of five kilograms half a metre below what holds it, already swinging.
constexpr float kBelow = 0.5f;
constexpr float kGrip = 0.5f; // newton metres

struct Holding
{
    PhysicsBodyId Body;
    PhysicsConstraintId Joint;
};

struct GrippingKind
{
    const char* Name;
    bool Swings; // else it slides, with nothing pulling on it
    PhysicsConstraintId (*Join)(PhysicsWorld&, PhysicsBodyId, float friction, const JointBreakLimits&);
};

JointFrame FrameOfLamp(const Vec3d& axis = Vec3d::Up())
{
    return { .Anchor = Vec3d::Up() * kBelow, .Axis = axis, .Normal = Vec3d::Right() };
}

const GrippingKind kGrippingKinds[] = {
    { "Ball", true,
      [](PhysicsWorld& world, PhysicsBodyId body, float friction, const JointBreakLimits& limits) {
          return world.AddBallConstraint({ .A = kWorld, .B = body, .AnchorInB = Vec3d::Up() * kBelow,
                                           .Friction = friction, .Break = limits });
      } },
    { "Hinge", true,
      [](PhysicsWorld& world, PhysicsBodyId body, float friction, const JointBreakLimits& limits) {
          return world.AddHingeConstraint({ .A = kWorld, .B = body,
                                            .FrameInA = { .Axis = kForward, .Normal = Vec3d::Right() },
                                            .FrameInB = FrameOfLamp(kForward), .Friction = friction, .Break = limits });
      } },
    { "SwingTwist", true,
      [](PhysicsWorld& world, PhysicsBodyId body, float friction, const JointBreakLimits& limits) {
          return world.AddSwingTwistConstraint({ .A = kWorld, .B = body, .FrameInB = FrameOfLamp(),
                                                 .MaxSwing = 1.5f, .MaxSwingAcross = 1.5f, .MinTwist = -kFree,
                                                 .MaxTwist = kFree, .Friction = friction, .Break = limits });
      } },
    { "Slider", false,
      [](PhysicsWorld& world, PhysicsBodyId body, float friction, const JointBreakLimits& limits) {
          return world.AddSliderConstraint({ .A = kWorld, .B = body,
                                             .FrameInA = { .Axis = Vec3d::Right(), .Normal = Vec3d::Up() },
                                             .FrameInB = { .Anchor = Vec3d::Up() * kBelow, .Axis = Vec3d::Right(),
                                                           .Normal = Vec3d::Up() },
                                             .Friction = friction, .Break = limits });
      } },
};

BodyDesc Lamp()
{
    BodyDesc lamp = Solid(kMover, BodyMotion::Dynamic, CollisionShape::MakeSphere(0.1f), Vec3d::Up() * -kBelow);
    lamp.Mass = 5.0f;
    return lamp;
}

class GrippingJoint : public testing::TestWithParam<GrippingKind>
{
protected:
    [[nodiscard]] static Holding Push(PhysicsWorld& world, float friction)
    {
        const PhysicsBodyId lamp = world.AddBody(Lamp());
        const PhysicsConstraintId joint = GetParam().Join(world, lamp, friction, {});
        world.SetLinearVelocity(lamp, Vec3d::Right());
        return { lamp, joint };
    }
};

INSTANTIATE_TEST_SUITE_P(Joints, GrippingJoint, testing::ValuesIn(kGrippingKinds),
                         [](const testing::TestParamInfo<GrippingKind>& tested) { return std::string(tested.param.Name); });
} // namespace

TEST_P(GrippingJoint, WhatItHoldsComesToRestAndSleepsWhereItMovesOnWithoutFriction)
{
    PhysicsWorld world;
    const Holding gripped = Push(world, kGrip);
    PhysicsWorld other;
    const Holding loose = Push(other, 0.0f);
    float fastest = 0.0f;
    for (int tick = 0; tick < 1200; ++tick)
    {
        world.Step(kDt);
        other.Step(kDt);
        if (tick >= 1000)
            fastest = std::max(fastest, other.GetLinearVelocity(loose.Body).Magnitude());
    }
    EXPECT_FALSE(world.IsBodyActive(gripped.Body));
    EXPECT_TRUE(other.IsBodyActive(loose.Body));
    EXPECT_GT(fastest, 0.7f);
    if (GetParam().Swings)
    {
        EXPECT_LT(std::abs(world.GetBodyTransform(gripped.Body).Position.X), 0.03f) << "it hangs all but straight";
    }
}

TEST_P(GrippingJoint, MovesTheSameTwice)
{
    const auto trace = [] {
        PhysicsWorld world;
        const std::vector<PhysicsBodyId> bodies{ Push(world, kGrip).Body };
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 300; ++tick)
        {
            world.Step(kDt);
            HashBodies(hash, world, bodies);
        }
        return hash;
    };
    EXPECT_EQ(trace(), trace());
}

TEST(JointFriction, IsNothingWhileAMotorDrivesAndIsBackWhenItIsOff)
{
    for (const GrippingKind* kind : { &kGrippingKinds[1], &kGrippingKinds[3] })
    {
        SCOPED_TRACE(kind->Name);
        const auto positions = [&](float friction) {
            PhysicsWorld world(Weightless());
            const PhysicsBodyId lamp = world.AddBody(Lamp());
            const PhysicsConstraintId joint = kind->Join(world, lamp, friction, {});
            const auto measured = [&] { return world.GetJointPosition(joint); };
            std::vector<float> seen;
            world.SetJointMotor(joint, { .Mode = JointMotorMode::Velocity, .Target = 1.0f, .MaxForce = 5.0f });
            for (int tick = 0; tick < 60; ++tick)
            {
                world.Step(kDt);
                seen.push_back(measured());
            }
            world.SetJointMotor(joint, {});
            StepTimes(world, 60);
            seen.push_back(measured());
            return seen;
        };
        std::vector<float> loose = positions(0.0f);
        std::vector<float> gripped = positions(20.0f);
        EXPECT_GT(loose.back(), loose[59] + 0.9f) << "it coasts";
        EXPECT_LT(gripped.back(), gripped[59] + 0.3f) << "it stops";
        loose.pop_back();
        gripped.pop_back();
        EXPECT_EQ(loose, gripped);
    }
}

// A ball that grips is made as another kind of joint, which has limits to leave open.
TEST(JointFriction, LeavesABallFreeAllRound)
{
    const auto turned = [](const Vec3d& about) {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId lamp = world.AddBody(Lamp());
        (void)world.AddBallConstraint({ .A = kWorld, .B = lamp, .AnchorInA = Lamp().Position, .Friction = 0.01f });
        world.SetAngularVelocity(lamp, about * 4.0f);
        float total = 0.0f;
        for (int tick = 0; tick < 70; ++tick)
        {
            const Quatf before = world.GetBodyTransform(lamp).Rotation;
            world.Step(kDt);
            total += TwistAbout(world.GetBodyTransform(lamp).Rotation * before.Inverse(), about);
        }
        return total;
    };
    for (const Vec3d& about : { Vec3d::Right(), kForward, Vec3d::Up() })
    {
        SCOPED_TRACE(testing::Message() << "about " << about.X << about.Y << about.Z);
        EXPECT_GT(turned(about), kFree + 0.5f);
    }
}

// Turned about its twist, about each way it leans, and about all of them at once. A hinge is asked about its axis alone.
TEST(JointFriction, BreaksAJointByTheTorqueItCarries)
{
    constexpr float kTurn = 0.1f;
    constexpr float kHard = 1000.0f;
    using Join = PhysicsConstraintId (*)(PhysicsWorld&, PhysicsBodyId, const JointBreakLimits&);
    const auto breaks = [](Join join, const Vec3d& about, float limit) {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId lamp = world.AddBody(Lamp());
        (void)join(world, lamp, { .Torque = limit });
        world.ApplyAngularImpulse(lamp, about.Normalized() * kTurn);
        world.Step(kDt);
        return !world.BrokenConstraints().empty();
    };
    const Vec3d middle = Vec3d::Up() * -kBelow;
    static const JointFrame kMiddle{ .Anchor = middle };
    const Join ball = [](PhysicsWorld& world, PhysicsBodyId lamp, const JointBreakLimits& limits) {
        return world.AddBallConstraint({ .A = kWorld, .B = lamp, .AnchorInA = kMiddle.Anchor, .Friction = kHard,
                                         .Break = limits });
    };
    const Join open = [](PhysicsWorld& world, PhysicsBodyId lamp, const JointBreakLimits& limits) {
        return world.AddSwingTwistConstraint({ .A = kWorld, .B = lamp, .FrameInA = kMiddle, .MaxSwing = 1.0f,
                                               .MaxSwingAcross = 1.0f, .MinTwist = -1.0f, .MaxTwist = 1.0f,
                                               .Friction = kHard, .Break = limits });
    };
    const Join shut = [](PhysicsWorld& world, PhysicsBodyId lamp, const JointBreakLimits& limits) {
        return world.AddSwingTwistConstraint({ .A = kWorld, .B = lamp, .FrameInA = kMiddle, .Friction = kHard,
                                               .Break = limits });
    };
    const Join hinge = [](PhysicsWorld& world, PhysicsBodyId lamp, const JointBreakLimits& limits) {
        return world.AddHingeConstraint({ .A = kWorld, .B = lamp, .FrameInA = kMiddle, .Friction = kHard,
                                          .Break = limits });
    };
    constexpr float kCarried = kTurn / kDt;
    const std::vector<Vec3d> everyWay{ Vec3d::Up(), Vec3d::Right(), kForward, Vec3d(1.0f, 1.0f, 1.0f) };
    const std::tuple<const char*, Join, std::vector<Vec3d>, bool> asked[] = {
        { "ball", ball, everyWay, true },
        { "swing and twist", open, everyWay, true },
        { "one with no room, whose limits may carry it too", shut, everyWay, false },
        { "hinge", hinge, { Vec3d::Up() }, true },
    };
    for (const auto& [name, join, ways, exact] : asked)
        for (const Vec3d& about : ways)
        {
            SCOPED_TRACE(testing::Message() << name << " about " << about.X << about.Y << about.Z);
            EXPECT_TRUE(breaks(join, about, 0.95f * kCarried));
            if (exact)
            {
                EXPECT_FALSE(breaks(join, about, 1.05f * kCarried));
            }
        }
}

TEST(JointFriction, BreaksASliderByTheForceItCarries)
{
    const auto breaks = [](float limit) {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId lamp = world.AddBody(Lamp());
        (void)world.AddSliderConstraint({ .A = kWorld, .B = lamp, .FrameInA = { .Anchor = Lamp().Position },
                                          .Friction = 1000.0f, .Break = { .Force = limit } });
        world.ApplyImpulse(lamp, Vec3d::Up());
        world.Step(kDt);
        return !world.BrokenConstraints().empty();
    };
    EXPECT_TRUE(breaks(0.95f / kDt));
    EXPECT_FALSE(breaks(1.05f / kDt));
}

TEST(JointFaults, KnowAGripAndAConeNoJointCanHave)
{
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kEndless = std::numeric_limits<float>::infinity();
    const std::pair<float, JointFault> grips[] = {
        { 0.0f, JointFault::None },        { 1.0e6f, JointFault::None },       { -1.0e-6f, JointFault::Friction },
        { kNan, JointFault::Friction },    { kEndless, JointFault::Friction },
    };
    for (const auto& [grip, fault] : grips)
    {
        EXPECT_EQ(FaultOf(BallConstraintDesc{ .Friction = grip }), fault) << grip;
        EXPECT_EQ(FaultOf(HingeConstraintDesc{ .Friction = grip }), fault) << grip;
        EXPECT_EQ(FaultOf(SliderConstraintDesc{ .Friction = grip }), fault) << grip;
        EXPECT_EQ(FaultOf(SwingTwistConstraintDesc{ .Friction = grip }), fault) << grip;
    }
    EXPECT_EQ(DescribeJointFault(JointFault::Friction), "The grip is below zero, or is not a number.");

    const std::pair<float, JointFault> leans[] = {
        { 0.0f, JointFault::None },           { kFree, JointFault::None },          { -1.0e-6f, JointFault::LimitsTooWide },
        { 3.15f, JointFault::LimitsTooWide }, { kNan, JointFault::LimitsTooWide },
    };
    for (const auto& [lean, fault] : leans)
    {
        EXPECT_EQ(FaultOf(SwingTwistConstraintDesc{ .MaxSwing = lean }), fault) << lean;
        EXPECT_EQ(FaultOf(SwingTwistConstraintDesc{ .MaxSwingAcross = lean }), fault) << lean;
    }
}
