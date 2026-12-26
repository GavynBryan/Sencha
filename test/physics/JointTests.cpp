// What each kind of joint leaves free, its limits and its motor.

#include "BodyTrace.h"
#include "JointScene.h"

#include <math/geometry/3d/SwingTwist.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace
{
using namespace JointScene;

constexpr EntityId kOther{ 3, 1 };
constexpr JointEnd kWorld = JointEnd::World();
constexpr float kInfinity = std::numeric_limits<float>::infinity();

Vec3d WorldPoint(const PhysicsWorld& world, PhysicsBodyId body, const Vec3d& point)
{
    return Compose(world.GetBodyTransform(body), { point, Quatf::Identity() }).Position;
}

// Right-handed, of a body that has only turned about the axis.
float TurnAbout(const PhysicsWorld& world, PhysicsBodyId body, const Vec3d& axis)
{
    const Quatf turn = world.GetBodyTransform(body).Rotation;
    return 2.0f * std::atan2(Vec3d(turn.X, turn.Y, turn.Z).Dot(axis), turn.W);
}

// A crate on a joint with a motor, from the world: a door on an upright hinge or a lift on
// an upright slider, each reading zero where it starts.
struct Driven
{
    PhysicsBodyId Crate;
    PhysicsConstraintId Joint;
};

struct DrivenKind
{
    const char* Name;
    float Inertia; // what the motor has to turn or move
    Driven (*Make)(PhysicsWorld&, float min, float max, const JointMotor&, const JointBreakLimits&);
    float (*Measured)(const PhysicsWorld&, PhysicsBodyId);
    float (*Speed)(const PhysicsWorld&, PhysicsBodyId);
};

const Vec3d kDoorEdge(-1.0f, 0.0f, 0.0f);

const DrivenKind kDrivenKinds[] = {
    { "Hinge", 1.0f + 1.0f / 6.0f,
      [](PhysicsWorld& world, float min, float max, const JointMotor& motor, const JointBreakLimits& limits) {
          const PhysicsBodyId crate = world.AddBody(Crate({}));
          return Driven{ crate, world.AddHingeConstraint({ .A = kWorld, .B = crate,
                                                           .FrameInA = { .Anchor = kDoorEdge },
                                                           .FrameInB = { .Anchor = kDoorEdge },
                                                           .MinAngle = std::max(min, -std::numbers::pi_v<float>),
                                                           .MaxAngle = std::min(max, std::numbers::pi_v<float>),
                                                           .Motor = motor,
                                                           .Break = limits }) };
      },
      [](const PhysicsWorld& world, PhysicsBodyId crate) { return TurnAbout(world, crate, Vec3d::Up()); },
      [](const PhysicsWorld& world, PhysicsBodyId crate) { return world.GetAngularVelocity(crate).Y; } },
    { "Slider", 1.0f,
      [](PhysicsWorld& world, float min, float max, const JointMotor& motor, const JointBreakLimits& limits) {
          const PhysicsBodyId crate = world.AddBody(Crate({}));
          return Driven{ crate, world.AddSliderConstraint({ .A = kWorld, .B = crate,
                                                            .MinPosition = min,
                                                            .MaxPosition = max,
                                                            .Motor = motor,
                                                            .Break = limits }) };
      },
      Height, [](const PhysicsWorld& world, PhysicsBodyId crate) { return world.GetLinearVelocity(crate).Y; } },
};

class DrivenJoint : public testing::TestWithParam<DrivenKind>
{
protected:
    [[nodiscard]] Driven Make(const JointMotor& motor, float min = -kInfinity, float max = kInfinity,
                              const JointBreakLimits& limits = {})
    {
        return GetParam().Make(Scene, min, max, motor, limits);
    }

    PhysicsWorld Scene{ Weightless() };
};

INSTANTIATE_TEST_SUITE_P(Joints, DrivenJoint, testing::ValuesIn(kDrivenKinds),
                         [](const testing::TestParamInfo<DrivenKind>& tested) { return std::string(tested.param.Name); });
} // namespace

TEST_P(DrivenJoint, ReachesTheSpeedItIsDrivenAtEitherWay)
{
    for (const float speed : { 2.0f, -2.0f })
    {
        const Driven driven = Make({ .Mode = JointMotorMode::Velocity, .Target = speed });
        StepTimes(Scene, 30);
        EXPECT_NEAR(GetParam().Speed(Scene, driven.Crate), speed, 0.01f);
        EXPECT_NEAR(Scene.GetJointPosition(driven.Joint), speed * 0.5f, 0.05f);
        EXPECT_NEAR(Scene.GetJointPosition(driven.Joint), GetParam().Measured(Scene, driven.Crate), 1e-3f);
        Scene.RemoveBody(driven.Crate);
    }
}

TEST_P(DrivenJoint, ReachesThePositionItIsDrivenToAndRests)
{
    const Driven driven = Make({ .Mode = JointMotorMode::Position, .Target = 1.0f });
    StepTimes(Scene, 180);
    EXPECT_NEAR(GetParam().Measured(Scene, driven.Crate), 1.0f, 0.01f);
    ASSERT_FALSE(Scene.IsBodyActive(driven.Crate));

    Scene.SetJointMotor(driven.Joint, { .Mode = JointMotorMode::Position, .Target = -0.5f });
    EXPECT_TRUE(Scene.IsBodyActive(driven.Crate));
    StepTimes(Scene, 180);
    EXPECT_NEAR(GetParam().Measured(Scene, driven.Crate), -0.5f, 0.01f);
    ASSERT_FALSE(Scene.IsBodyActive(driven.Crate));

    Scene.SetJointMotor(driven.Joint, { .Mode = JointMotorMode::Position, .Target = -0.5f });
    EXPECT_FALSE(Scene.IsBodyActive(driven.Crate)) << "the same motor again does nothing";
}

TEST_P(DrivenJoint, PushesNoHarderThanItsMaximum)
{
    for (const JointMotorMode mode : { JointMotorMode::Velocity, JointMotorMode::Position })
    {
        const Driven driven = Make({ .Mode = mode, .Target = 3.0f, .MaxForce = 1.5f });
        StepTimes(Scene, 30);
        EXPECT_NEAR(GetParam().Speed(Scene, driven.Crate), 0.5f * 1.5f / GetParam().Inertia, 0.02f);
        Scene.RemoveBody(driven.Crate);
    }
}

TEST_P(DrivenJoint, TurnedOffItCoasts)
{
    const Driven driven = Make({ .Mode = JointMotorMode::Velocity, .Target = 2.0f });
    StepTimes(Scene, 5);
    Scene.SetJointMotor(driven.Joint, {});
    Scene.ApplyImpulse(driven.Crate, Scene.GetLinearVelocity(driven.Crate) * -0.5f);
    StepTimes(Scene, 10);
    EXPECT_GT(GetParam().Speed(Scene, driven.Crate), 0.5f);
    EXPECT_LT(GetParam().Speed(Scene, driven.Crate), 1.5f) << "nothing drives it back up";
}

TEST_P(DrivenJoint, StopsAtItsLimits)
{
    for (const float speed : { 2.0f, -2.0f })
    {
        const Driven driven =
            Make({ .Mode = JointMotorMode::Velocity, .Target = speed, .MaxForce = 20.0f }, -0.4f, 0.7f);
        StepTimes(Scene, 120);
        EXPECT_NEAR(GetParam().Measured(Scene, driven.Crate), speed > 0.0f ? 0.7f : -0.4f, 0.02f);
        Scene.RemoveBody(driven.Crate);
    }
    const Driven beyond = Make({ .Mode = JointMotorMode::Position, .Target = 3.0f }, -0.4f, 0.7f);
    StepTimes(Scene, 180);
    EXPECT_NEAR(GetParam().Measured(Scene, beyond.Crate), 0.7f, 0.02f);
}

TEST_P(DrivenJoint, AMotorLeftAgainstItsLimitTurnsRoundAtOnce)
{
    for (const float strength : { kInfinity, 500.0f })
    {
        const Driven driven = Make({ .Mode = JointMotorMode::Velocity, .Target = 1.0f, .MaxForce = strength }, 0.0f, 0.5f);
        StepTimes(Scene, 600);
        EXPECT_NEAR(Scene.GetJointPosition(driven.Joint), 0.5f, 0.01f) << strength;
        Scene.SetJointMotor(driven.Joint, { .Mode = JointMotorMode::Velocity, .Target = -1.0f, .MaxForce = strength });
        StepTimes(Scene, 15);
        EXPECT_NEAR(Scene.GetJointPosition(driven.Joint), 0.25f, 0.03f) << strength;
        Scene.RemoveBody(driven.Crate);
    }
}

TEST_P(DrivenJoint, AMotorWithAnAccelerationComesUpToItsSpeedAndSlowsForItsLimit)
{
    const Driven driven = Make({ .Mode = JointMotorMode::Velocity, .Target = 2.0f, .Acceleration = 4.0f }, 0.0f, 3.0f);
    float before = 0.0f;
    float fastest = 0.0f;
    for (int step = 0; step < 180; ++step)
    {
        StepTimes(Scene, 1);
        const float speed = GetParam().Speed(Scene, driven.Crate);
        ASSERT_LE(std::abs(speed - before), 4.0f / 60.0f + 0.01f) << step;
        fastest = std::max(fastest, speed);
        before = speed;
    }
    EXPECT_NEAR(fastest, 2.0f, 0.02f);
    EXPECT_NEAR(Scene.GetJointPosition(driven.Joint), 3.0f, 0.01f);
    EXPECT_NEAR(before, 0.0f, 1e-3f);
}

TEST_P(DrivenJoint, AMotorHeldByItsOwnLimitIsNoLoad)
{
    const Driven driven = Make({ .Mode = JointMotorMode::Velocity, .Target = 0.1f, .MaxForce = 500.0f }, -0.4f, 0.05f,
                               { .Force = 50.0f, .Torque = 50.0f });
    StepTimes(Scene, 120);
    EXPECT_TRUE(Scene.IsConstraintValid(driven.Joint));
    EXPECT_NEAR(GetParam().Measured(Scene, driven.Crate), 0.05f, 0.02f);
}

TEST_P(DrivenJoint, AMotorOnAnythingElseIsIgnored)
{
    const PhysicsBodyId crate = Scene.AddBody(Crate(Vec3d(10.0f, 0.0f, 0.0f)));
    const PhysicsConstraintId ball =
        Scene.AddBallConstraint({ .A = kWorld, .B = crate, .AnchorInA = Vec3d(10.0f, 0.0f, 0.0f) });
    const Driven driven = Make({});
    Scene.RemoveConstraint(driven.Joint);
    StepTimes(Scene, 60);
    ASSERT_FALSE(Scene.IsBodyActive(crate));
    for (const PhysicsConstraintId id : { ball, driven.Joint, PhysicsConstraintId{} })
    {
        Scene.SetJointMotor(id, { .Mode = JointMotorMode::Velocity, .Target = 2.0f });
        EXPECT_EQ(Scene.GetJointPosition(id), 0.0f);
    }
    EXPECT_FALSE(Scene.IsBodyActive(crate));
}

TEST_P(DrivenJoint, RefusesAMotorThatMeansNothing)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const Driven driven = Make({});
#ifdef NDEBUG
    const Driven refused = Make({ .MaxForce = -1.0f });
    EXPECT_FALSE(refused.Joint.IsValid());
    Scene.RemoveBody(refused.Crate);
    Scene.SetJointMotor(driven.Joint, { .Mode = JointMotorMode::Velocity, .Target = nan, .MaxForce = 1.0f });
    Scene.Step(kDt);
    EXPECT_EQ(Scene.GetJointPosition(driven.Joint), 0.0f);
#else
    EXPECT_DEATH((void)Make({ .MaxForce = -1.0f }), "A joint needs");
    EXPECT_DEATH(Scene.SetJointMotor(driven.Joint, { .Target = nan }), "SetJointMotor");
#endif
}

TEST(BallConstraint, HoldsThePointAndLeavesEveryTurnFree)
{
    for (const Vec3d& axis : { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) })
    {
        PhysicsWorld world(Weightless());
        const Vec3d corner(0.5f, 0.5f, 0.5f);
        const PhysicsBodyId crate = world.AddBody(Crate({}));
        (void)world.AddBallConstraint({ .A = kWorld, .B = crate, .AnchorInA = corner, .AnchorInB = corner });
        world.ApplyAngularImpulse(crate, axis);
        for (int tick = 0; tick < 60; ++tick)
        {
            world.Step(kDt);
            ASSERT_LT((WorldPoint(world, crate, corner) - corner).Magnitude(), 0.01f) << tick;
        }
        EXPECT_GT(AngleBetween(Quatf::Identity(), world.GetBodyTransform(crate).Rotation), 0.5f);
    }
}

TEST(HingeConstraint, TurnsAboutItsAxisAlone)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId door = world.AddBody(Crate({}));
    const Vec3d axis = Vec3d(1.0f, 2.0f, 0.0f).Normalized();
    const JointFrame edge{ .Anchor = kDoorEdge, .Axis = axis * 3.0f, .Normal = Vec3d(0.0f, 0.3f, 2.0f) };
    const PhysicsConstraintId hinge =
        world.AddHingeConstraint({ .A = kWorld, .B = door, .FrameInA = edge, .FrameInB = edge });
    world.ApplyAngularImpulse(door, Vec3d(1.0f, 0.5f, 1.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        world.Step(kDt);
        const Vec3d turned = world.GetBodyTransform(door).Rotation.RotateVector(axis);
        ASSERT_LT((turned - axis).Magnitude(), 0.01f) << tick;
        ASSERT_LT((WorldPoint(world, door, kDoorEdge) - kDoorEdge).Magnitude(), 0.01f) << tick;
    }
    EXPECT_GT(std::abs(TurnAbout(world, door, axis)), 0.5f);
    EXPECT_NEAR(world.GetJointPosition(hinge), TurnAbout(world, door, axis), 0.01f);
}

// A level remade from a save: the door stands open, and its frames still say where shut is.
TEST(HingeConstraint, ReadsFromWhereItsFramesAgreeNotFromWhereItWasMade)
{
    PhysicsWorld world(Weightless());
    const Quatf open = Quatf::FromAxisAngle(Vec3d::Up(), 0.6f);
    const PhysicsBodyId door =
        world.AddBody(At(Crate({}), { kDoorEdge - open.RotateVector(kDoorEdge), open }));
    const PhysicsConstraintId hinge = world.AddHingeConstraint(
        { .A = kWorld,
          .B = door,
          .FrameInA = { .Anchor = kDoorEdge },
          .FrameInB = { .Anchor = kDoorEdge },
          .MaxAngle = 0.9f });
    EXPECT_NEAR(world.GetJointPosition(hinge), 0.6f, 1e-3f);
    StepTimes(world, 30);
    EXPECT_NEAR(world.GetJointPosition(hinge), 0.6f, 1e-3f);
}

TEST(SliderConstraint, MovesAlongItsAxisAlone)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(Crate({}));
    const Vec3d axis = Vec3d(1.0f, 2.0f, 0.0f).Normalized();
    const JointFrame track{ .Axis = axis, .Normal = Vec3d(0.0f, 0.0f, 1.0f) };
    const PhysicsConstraintId slider =
        world.AddSliderConstraint({ .A = kWorld, .B = crate, .FrameInA = track, .FrameInB = track });
    world.ApplyImpulseAt(crate, Vec3d(2.0f, 2.0f, 2.0f), Vec3d(0.5f, 0.0f, 0.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        world.Step(kDt);
        const BodyTransform pose = world.GetBodyTransform(crate);
        ASSERT_LT(pose.Position.Cross(axis).Magnitude(), 0.01f) << tick;
        ASSERT_LT(AngleBetween(Quatf::Identity(), pose.Rotation), 0.01f) << tick;
    }
    EXPECT_NEAR(world.GetJointPosition(slider), Vec3d(2.0f, 2.0f, 2.0f).Dot(axis), 0.05f);
}

TEST(SliderConstraint, AMotorHoldsALoadACentimetreBelowItsTarget)
{
    PhysicsWorld world;
    const Driven lift =
        kDrivenKinds[1].Make(world, -kInfinity, kInfinity, { .Mode = JointMotorMode::Position, .Target = 1.0f }, {});
    StepTimes(world, 180);
    EXPECT_NEAR(world.GetJointPosition(lift.Joint), 0.99f, 0.005f);
}

TEST(DistanceConstraint, IsFreeBetweenItsDistancesAndStopsAtEach)
{
    for (const float push : { 1.0f, -1.0f })
    {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(2.0f, 0.0f, 0.0f)));
        (void)world.AddDistanceConstraint({ .A = kWorld, .B = crate, .MinDistance = 1.0f, .MaxDistance = 3.0f });
        world.SetLinearVelocity(crate, Vec3d(push, 0.0f, 0.0f));
        StepTimes(world, 30);
        EXPECT_NEAR(world.GetLinearVelocity(crate).X, push, 1e-3f) << "nothing holds it on the way";
        StepTimes(world, 90);
        EXPECT_NEAR(world.GetBodyTransform(crate).Position.X, 2.0f + push, 0.02f);
    }
}

TEST(SwingTwistConstraint, LeansWithinItsConeAndTurnsWithinItsTwist)
{
    const auto after = [](const Vec3d& spin) {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId link = world.AddBody(Crate(Vec3d(0.0f, -1.0f, 0.0f)));
        (void)world.AddSwingTwistConstraint({ .A = kWorld, .B = link,
                                              .FrameInB = { .Anchor = Vec3d::Up() },
                                              .MaxSwing = 0.5f,
                                              .MaxSwingAcross = 0.5f,
                                              .MinTwist = 0.0f,
                                              .MaxTwist = 0.3f });
        world.ApplyAngularImpulse(link, spin);
        float lean = 0.0f;
        float leastTwist = 0.0f;
        float mostTwist = 0.0f;
        for (int tick = 0; tick < 120; ++tick)
        {
            world.Step(kDt);
            const Quatf turn = world.GetBodyTransform(link).Rotation;
            lean = std::max(lean, std::acos(std::min(1.0f, turn.RotateVector(Vec3d::Up()).Y)));
            const float twist = 2.0f * std::atan2(turn.Y, turn.W);
            leastTwist = std::min(leastTwist, twist);
            mostTwist = std::max(mostTwist, twist);
            EXPECT_LT(WorldPoint(world, link, Vec3d::Up()).Magnitude(), 0.01f) << tick;
        }
        return Vec3d(lean, leastTwist, mostTwist);
    };
    for (const Vec3d& sideways : { Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, -2.0f), Vec3d(1.5f, 0.0f, 1.5f) })
    {
        const Vec3d leant = after(sideways);
        EXPECT_NEAR(leant.X, 0.5f, 0.06f);
        EXPECT_NEAR(leant.Z, 0.0f, 0.02f);
    }
    EXPECT_NEAR(after(Vec3d(0.0f, 0.3f, 0.0f)).Z, 0.3f, 0.05f);
    EXPECT_NEAR(after(Vec3d(0.0f, -0.3f, 0.0f)).Y, 0.0f, 0.05f);
}

// Held against its limit by a push one way, however far round the cone it slides from there.
TEST(SwingTwistConstraint, LeansWithinTheOvalSwingLimitDescribes)
{
    const SwingLimit limits[] = { { .Toward = 0.9f, .Across = 0.4f }, { .Toward = 0.3f, .Across = 1.2f },
                                  { .Toward = 2.4f, .Across = 0.8f }, { .Toward = 0.7f, .Across = 0.7f } };
    for (const SwingLimit& limit : limits)
    {
        std::vector<float> ways;
        for (int push = 0; push < 16; ++push)
        {
            PhysicsWorld world(Weightless());
            BodyDesc desc = Crate({});
            desc.AngularDamping = 6.0f;
            const PhysicsBodyId link = world.AddBody(desc);
            (void)world.AddSwingTwistConstraint({ .A = kWorld, .B = link, .MaxSwing = limit.Toward,
                                                  .MaxSwingAcross = limit.Across });
            const float way = static_cast<float>(push) * std::numbers::pi_v<float> / 8.0f;
            const Vec3d toward = Leant(Vec3d::Up(), Vec3d::Right(), { .Angle = 0.5f * std::numbers::pi_v<float>, .Way = way });
            AxisLean lean;
            for (int tick = 0; tick < 400; ++tick)
            {
                const Vec3d up = world.GetBodyTransform(link).Rotation.RotateVector(Vec3d::Up());
                world.ApplyAngularImpulse(link, up.Cross(toward) * 0.02f);
                world.Step(kDt);
                lean = LeanOf(world.GetBodyTransform(link).Rotation, Vec3d::Up(), Vec3d::Right());
                ASSERT_LT(lean.Angle, MostLean(limit, lean.Way) + 0.03f) << limit.Toward << " push " << push;
            }
            if (const float most = MostLean(limit, lean.Way); most < 0.5f * std::numbers::pi_v<float>)
            {
                EXPECT_NEAR(lean.Angle, most, 0.02f) << limit.Toward << " push " << push << " way " << lean.Way;
            }
            ways.push_back(lean.Way);
        }
        std::ranges::sort(ways);
        float widestGap = 0.0f;
        for (std::size_t at = 1; at < ways.size(); ++at)
            widestGap = std::max(widestGap, ways[at] - ways[at - 1]);
        EXPECT_LT(widestGap, 1.4f) << "it was held all round the cone";
    }
}

TEST(SwingTwistConstraint, LeansTowardItsNormalByOneWidthAndSquareToItByTheOther)
{
    const auto leansTo = [](const Vec3d& toward) {
        PhysicsWorld world(Weightless());
        BodyDesc desc = Crate({});
        desc.AngularDamping = 6.0f;
        const PhysicsBodyId link = world.AddBody(desc);
        (void)world.AddSwingTwistConstraint({ .A = kWorld, .B = link,
                                              .FrameInA = { .Normal = Vec3d::Right() },
                                              .FrameInB = { .Normal = Vec3d::Right() },
                                              .MaxSwing = 0.9f, .MaxSwingAcross = 0.4f });
        for (int tick = 0; tick < 400; ++tick)
        {
            const Vec3d up = world.GetBodyTransform(link).Rotation.RotateVector(Vec3d::Up());
            world.ApplyAngularImpulse(link, up.Cross(toward) * 0.02f);
            world.Step(kDt);
        }
        return world.GetBodyTransform(link).Rotation.RotateVector(Vec3d::Up());
    };
    for (const float side : { 1.0f, -1.0f })
    {
        EXPECT_NEAR(leansTo(Vec3d::Right() * side).X, side * std::sin(0.9f), 0.02f);
        EXPECT_NEAR(leansTo(Vec3d(0.0f, 0.0f, side)).Z, side * std::sin(0.4f), 0.02f);
    }
}

TEST(PulleyConstraint, TheHeavierEndDrawsTheOtherUpByTheRatio)
{
    for (const float ratio : { 1.0f, 2.0f })
    {
        PhysicsWorld world;
        BodyDesc heavy = Crate(Vec3d(-3.0f, 5.0f, 0.0f));
        heavy.Mass = 4.0f;
        const PhysicsBodyId weight = world.AddBody(heavy);
        const PhysicsBodyId counter = world.AddBody(Crate(Vec3d(3.0f, 5.0f, 0.0f), kOther));
        (void)world.AddPulleyConstraint({ .A = weight,
                                          .B = counter,
                                          .WorldPointA = Vec3d(-3.0f, 9.0f, 0.0f),
                                          .WorldPointB = Vec3d(3.0f, 9.0f, 0.0f),
                                          .Ratio = ratio,
                                          .Length = 4.0f + ratio * 4.0f });
        StepTimes(world, 40);
        const float fell = 5.0f - Height(world, weight);
        EXPECT_GT(fell, 0.5f);
        EXPECT_NEAR(Height(world, counter) - 5.0f, fell / ratio, 0.01f);
    }
}

TEST(PulleyConstraint, AKinematicEndWindsTheOtherUp)
{
    for (const bool winchIsA : { true, false })
    {
        PhysicsWorld world;
        // Wound in off its own origin as it turns, so its spin pulls the rope too.
        const PhysicsBodyId winch = world.AddBody(
            Solid(kGround, BodyMotion::Kinematic, CollisionShape::MakeSphere(0.2f), Vec3d(-3.0f, 5.0f, 0.0f)));
        const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(3.0f, 5.0f, 0.0f)));
        const Vec3d arm(-1.0f, 0.0f, 0.0f);
        const Vec3d overWinch(-4.0f, 9.0f, 0.0f);
        const Vec3d overCrate(3.0f, 9.0f, 0.0f);
        (void)world.AddPulleyConstraint({ .A = winchIsA ? winch : crate,
                                          .B = winchIsA ? crate : winch,
                                          .AnchorInA = winchIsA ? arm : Vec3d::Zero(),
                                          .AnchorInB = winchIsA ? Vec3d::Zero() : arm,
                                          .WorldPointA = winchIsA ? overWinch : overCrate,
                                          .WorldPointB = winchIsA ? overCrate : overWinch,
                                          .Length = 8.0f });
        for (int tick = 1; tick <= 60; ++tick)
        {
            const float time = static_cast<float>(tick) * kDt;
            world.MoveKinematicBody(winch, Vec3d(-3.0f, 5.0f - time, 0.0f),
                                    Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), 0.5f * time), kDt);
            world.Step(kDt);
            const float wound = (WorldPoint(world, winch, arm) - overWinch).Magnitude();
            ASSERT_NEAR(9.0f - Height(world, crate), 8.0f - wound, 0.01f) << tick;
        }
        EXPECT_GT(Height(world, crate), 6.0f);
    }
}

// Ten newtons hang from B's side of a rope of two to one, so A's side pulls five.
TEST(PulleyConstraint, ItsLoadIsThePullOnAsSide)
{
    for (const float limit : { 4.0f, 6.0f })
    {
        PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d(0.0f, -10.0f, 0.0f) });
        const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 4.0f, 0.0f)));
        const PhysicsConstraintId rope = world.AddPulleyConstraint({ .A = kWorld,
                                                                     .B = crate,
                                                                     .AnchorInA = Vec3d(3.0f, 4.0f, 0.0f),
                                                                     .WorldPointA = Vec3d(3.0f, 6.0f, 0.0f),
                                                                     .WorldPointB = Vec3d(0.0f, 6.0f, 0.0f),
                                                                     .Ratio = 2.0f,
                                                                     .Length = 6.0f,
                                                                     .Break = { .Force = limit } });
        StepTimes(world, 30);
        EXPECT_EQ(world.IsConstraintValid(rope), limit > 5.0f);
    }
}

TEST(PulleyConstraint, ItsRopePullsAndNeverPushes)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(Crate({}));
    (void)world.AddPulleyConstraint(
        { .A = kWorld,
          .B = crate,
          .WorldPointA = Vec3d::Up(),
          .WorldPointB = Vec3d(0.0f, 4.0f, 0.0f),
          .Length = 5.0f });
    world.SetLinearVelocity(crate, Vec3d::Up());
    StepTimes(world, 60);
    EXPECT_NEAR(Height(world, crate), 1.0f, 0.01f);
}

TEST(JointDescriptions, AreRefusedWhenTheyDescribeNoJoint)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d::Up()));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto refused = [](const auto& add) {
#ifdef NDEBUG
        EXPECT_FALSE(add().IsValid());
#else
        EXPECT_DEATH((void)add(), "A joint needs");
#endif
    };

    const Vec3d up = Vec3d::Up();
    refused([&] {
        return world.AddFixedConstraint({ .A = kWorld, .B = crate, .BInA = { {}, Quatf(0.0f, 0.0f, 0.0f, 0.0f) } });
    });
    refused([&] {
        return world.AddBallConstraint({ .A = kWorld, .B = crate, .AnchorInB = { 0.0f, kInfinity, 0.0f } });
    });

    refused([&] {
        return world.AddHingeConstraint({ .A = kWorld, .B = crate, .FrameInA = { .Axis = Vec3d::Zero() } });
    });
    refused([&] {
        return world.AddHingeConstraint({ .A = kWorld, .B = crate, .FrameInB = { .Axis = { nan, 0.0f, 0.0f } } });
    });
    refused([&] { return world.AddHingeConstraint({ .A = kWorld, .B = crate, .MinAngle = 0.2f, .MaxAngle = -0.2f }); });
    refused([&] { return world.AddHingeConstraint({ .A = kWorld, .B = crate, .MinAngle = 0.1f, .MaxAngle = 0.5f }); });
    refused([&] { return world.AddHingeConstraint({ .A = kWorld, .B = crate, .MinAngle = -4.0f, .MaxAngle = 0.0f }); });
    refused([&] { return world.AddHingeConstraint({ .A = kWorld, .B = crate, .MinAngle = 0.0f, .MaxAngle = 0.0f }); });

    refused([&] {
        return world.AddSliderConstraint({ .A = kWorld, .B = crate, .FrameInB = { .Normal = up * -2.0f } });
    });
    refused([&] { return world.AddSliderConstraint({ .A = kWorld, .B = crate, .MinPosition = nan }); });

    refused([&] {
        return world.AddSwingTwistConstraint({ .A = kWorld, .B = crate, .FrameInA = { .Axis = { 1.0f, 0.0f, 0.0f } } });
    });
    refused([&] { return world.AddSwingTwistConstraint({ .A = kWorld, .B = crate, .MaxSwing = -0.1f }); });
    refused([&] { return world.AddSwingTwistConstraint({ .A = kWorld, .B = crate, .MaxSwingAcross = 3.2f }); });
    refused([&] { return world.AddBallConstraint({ .A = kWorld, .B = crate, .Friction = -0.1f }); });
    refused([&] { return world.AddHingeConstraint({ .A = kWorld, .B = crate, .Friction = kInfinity }); });
    refused([&] {
        return world.AddSwingTwistConstraint({ .A = kWorld, .B = crate, .MinTwist = 0.2f, .MaxTwist = 0.1f });
    });

    refused([&] {
        return world.AddDistanceConstraint({ .A = kWorld, .B = crate, .MinDistance = 2.0f, .MaxDistance = 1.0f });
    });
    refused([&] {
        return world.AddDistanceConstraint({ .A = kWorld, .B = crate, .MinDistance = -1.0f, .MaxDistance = 1.0f });
    });

    refused([&] { return world.AddPulleyConstraint({ .A = kWorld, .B = crate }); });
    refused([&] { return world.AddPulleyConstraint({ .A = kWorld, .B = crate, .Ratio = 0.0f, .Length = 1.0f }); });
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

namespace
{
struct JointTrace
{
    std::uint64_t Hash = kFnv1aOffsetBasis;
    int BrokeAtTick = -1;
};

// A row of loads on every kind of joint, joined to the next by a ball and tied back to the
// world, over a floor; a door and a lift whose motors change, and a blow that breaks a joint.
JointTrace RunJointScene()
{
    PhysicsWorld world;
    BodyDesc floor = Ground();
    floor.Position.Y = -3.0f;
    std::vector<PhysicsBodyId> bodies{ world.AddBody(floor) };
    const auto hang = [&](const JointKind& kind, float x, const JointBreakLimits& limits) {
        bodies.push_back(HangCrate(world, kind, { .Break = limits }, x).Crate);
        return bodies.back();
    };
    PhysicsBodyId previous;
    float x = 0.0f;
    for (const JointKind& kind : kJointKinds)
    {
        const PhysicsBodyId crate = hang(kind, x, {});
        if (previous.IsValid())
            (void)world.AddBallConstraint({ .A = previous,
                                            .B = crate,
                                            .AnchorInA = Vec3d(1.0f, 0.0f, 0.0f),
                                            .AnchorInB = Vec3d(-1.0f, 0.0f, 0.0f) });
        previous = crate;
        x += 2.0f;
    }
    (void)world.AddDistanceConstraint(
        { .A = previous, .B = kWorld, .AnchorInB = Vec3d(x, kLoadHeight, 0.0f), .MaxDistance = 2.5f });
    const PhysicsBodyId struck = hang(kJointKinds[0], -10.0f, { .Torque = 100.0f });
    std::vector<Driven> driven;
    for (const DrivenKind& kind : kDrivenKinds)
    {
        driven.push_back(
            kind.Make(world, -1.0f, 1.0f, { .Mode = JointMotorMode::Velocity, .Target = 1.5f, .MaxForce = 30.0f }, {}));
        bodies.push_back(driven.back().Crate);
    }
    world.ExcludePair(driven[0].Crate, driven[1].Crate);

    JointTrace trace;
    for (int tick = 0; tick < 600; ++tick)
    {
        if (tick == 60)
            world.ApplyImpulse(bodies[2], Vec3d(1.0f, 2.0f, 6.0f));
        for (const Driven& part : driven)
            if (tick == 120)
                world.SetJointMotor(part.Joint,
                                    { .Mode = JointMotorMode::Position, .Target = -0.5f, .MaxForce = 30.0f });
        if (tick == 200)
            world.ApplyImpulseAt(struck, Vec3d(0.0f, 0.0f, 5.0f), Vec3d(-9.5f, kLoadHeight, 0.0f));
        world.Step(kDt);
        if (!world.BrokenConstraints().empty() && trace.BrokeAtTick < 0)
            trace.BrokeAtTick = tick;
        HashBodies(trace.Hash, world, bodies);
    }
    return trace;
}
} // namespace

// One constant for every platform and build configuration, as PhysicsWorld.TraceHashIsStable.
TEST(JointTrace, HashIsStable)
{
    constexpr std::uint64_t kExpected = 0x8bb7c6b081561b2cull;
    const JointTrace first = RunJointScene();
    const JointTrace second = RunJointScene();
    EXPECT_EQ(first.BrokeAtTick, 200);
    EXPECT_EQ(first.Hash, second.Hash) << "the same scene twice in one process";
    EXPECT_EQ(first.Hash, kExpected) << std::hex << "0x" << first.Hash;
}
