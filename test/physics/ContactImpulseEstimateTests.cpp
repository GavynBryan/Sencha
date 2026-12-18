#include "ContactScene.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>

// How far ContactEvent::EstimatedImpulse is from what the solver applied, read back
// as mass times the change in velocity that gravity does not explain.

using namespace ContactScene;

namespace
{
constexpr float kMass = 2.0f;
constexpr float kWeightImpulse = kMass * 9.81f * kDt;

struct Measured
{
    float Estimated = 0.0f;
    float Applied = 0.0f;
};

BodyDesc Weighted(BodyDesc desc)
{
    desc.Mass = kMass;
    return desc;
}

void Report(const char* what, const Measured& measured)
{
    std::printf("[ MEASURED ] %s: estimated %.4f, applied %.4f N s\n", what, measured.Estimated, measured.Applied);
}

Measured StepAndMeasure(PhysicsWorld& world, PhysicsBodyId body)
{
    const Vec3d unopposed = world.GetLinearVelocity(body) + Gravity{}.Acceleration() * (world.GetGravityScale(body) * kDt);
    world.Step(kDt);
    const float applied = (world.GetLinearVelocity(body) - unopposed).Magnitude() * kMass;
    return { .Estimated = world.ContactEvents().empty() ? 0.0f : world.ContactEvents().front().EstimatedImpulse,
             .Applied = applied };
}
} // namespace

TEST(ContactImpulseEstimate, AFlatLandingMatchesWhatTheSolverApplied)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Weighted(Crate(Vec3d(0.0f, 0.5f, 0.0f))));
    world.SetLinearVelocity(crate, Vec3d(0.0f, -5.0f, 0.0f));

    const Measured landing = StepAndMeasure(world, crate);
    Report("flat landing at 5 m/s", landing);
    EXPECT_NEAR(landing.Applied, kMass * 5.0f + kWeightImpulse, 0.05f);
    EXPECT_NEAR(landing.Estimated, landing.Applied, 0.02f * landing.Applied);
}

// Found up to 2 cm early, a body is stopped over two steps: the solver first lets it
// close the gap. The estimate gives the whole landing in the first.
TEST(ContactImpulseEstimate, ALandingSplitOverTwoStepsIsEstimatedWholeInTheFirst)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Weighted(Crate(Vec3d(0.0f, 0.515f, 0.0f))));
    world.SetLinearVelocity(crate, Vec3d(0.0f, -5.0f, 0.0f));

    const Measured first = StepAndMeasure(world, crate);
    const Measured second = StepAndMeasure(world, crate);
    Report("split landing, first step", first);
    Report("split landing, second step", second);
    EXPECT_LT(first.Applied, 0.9f * first.Estimated);
    EXPECT_NEAR(first.Estimated, first.Applied + second.Applied - kWeightImpulse, 0.02f * first.Estimated);
}

TEST(ContactImpulseEstimate, ADropFromAMetreIsEstimatedAtItsLanding)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Weighted(Crate(Vec3d(0.0f, 1.5f, 0.0f))));
    Measured landing;
    for (int step = 0; step < 120 && world.ContactEvents().empty(); ++step)
        landing = StepAndMeasure(world, crate);
    ASSERT_FALSE(world.ContactEvents().empty());
    Report("drop from 1 m", landing);
    EXPECT_NEAR(landing.Estimated, kMass * std::sqrt(2.0f * 9.81f), 0.05f * landing.Estimated);
    EXPECT_NEAR(landing.Estimated, landing.Applied, 0.02f * landing.Applied);
}

TEST(ContactImpulseEstimate, ABounceIncludesTheRebound)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc desc = Weighted(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    desc.Shape = CollisionShape::MakeSphere(0.5f);
    desc.Restitution = 0.5f;
    const PhysicsBodyId ball = world.AddBody(desc);
    world.SetLinearVelocity(ball, Vec3d(0.0f, -6.0f, 0.0f));

    const Measured bounce = StepAndMeasure(world, ball);
    Report("bounce of 0.5 at 6 m/s", bounce);
    EXPECT_NEAR(bounce.Applied, kMass * 9.0f, 0.5f);
    EXPECT_NEAR(bounce.Estimated, bounce.Applied, 0.03f * bounce.Applied);
}

// The estimate knows one pair at a time. The ground carries the whole stack and is
// estimated to carry one crate; crates falling together are not seen to press at all.
TEST(ContactImpulseEstimate, InAStackItMissesTheWeightFromAbove)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    std::vector<PhysicsBodyId> stack;
    for (std::uint32_t level = 0; level < 4; ++level)
        stack.push_back(world.AddBody(Weighted(
            Crate(Vec3d(0.0f, 0.5f + static_cast<float>(level), 0.0f), EntityId{ 10 + level, 1 }))));
    const auto momentum = [&] {
        Vec3d sum = Vec3d::Zero();
        for (const PhysicsBodyId body : stack)
            sum = sum + world.GetLinearVelocity(body) * kMass;
        return sum.Y;
    };
    float before = 0.0f;
    for (int tick = 0; tick < 120; ++tick)
    {
        for (const PhysicsBodyId body : stack)
            world.WakeBody(body);
        before = momentum();
        world.Step(kDt);
    }

    ASSERT_EQ(world.ContactEvents().size(), 4u);
    const ContactEvent& ground = world.ContactEvents().front();
    ASSERT_EQ(ground.Contact.FirstEntity, kGround);
    const Measured underStack{ .Estimated = ground.EstimatedImpulse,
                               .Applied = momentum() - before + 4.0f * kWeightImpulse };
    Report("ground under four crates", underStack);
    EXPECT_NEAR(underStack.Applied, 4.0f * kWeightImpulse, 0.05f);
    EXPECT_NEAR(underStack.Estimated, kWeightImpulse, 0.1f * kWeightImpulse);
    for (const ContactEvent& event : world.ContactEvents().subspan(1))
        EXPECT_LT(event.EstimatedImpulse, 0.1f * kWeightImpulse);
}

// A swept body is found metres ahead of where its step began.
TEST(ContactImpulseEstimate, ASweptBodyStrikingAtAnAngleIsNotUnderestimated)
{
    PhysicsWorld world;
    (void)world.AddBody(Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 20.0f, 20.0f)),
                              Vec3d(3.5f, 0.0f, 0.0f)));
    BodyDesc desc = Weighted(Crate(Vec3d(1.0f, 0.0f, 0.0f)));
    desc.Shape = CollisionShape::MakeSphere(0.1f);
    desc.GravityScale = 0.0f;
    desc.Friction = 0.0f;
    desc.MotionQuality = BodyMotionQuality::Swept;
    const PhysicsBodyId shot = world.AddBody(desc);
    world.SetLinearVelocity(shot, Vec3d(150.0f, 150.0f, 0.0f));

    const Measured strike = StepAndMeasure(world, shot);
    Report("swept ball at 45 degrees", strike);
    ASSERT_EQ(world.ContactEvents().size(), 1u);
    EXPECT_EQ(world.ContactEvents().front().Transition, ContactTransition::Began);
    EXPECT_NEAR(world.ContactEvents().front().Contact.Point.X, 3.0f, 0.02f);
    EXPECT_NEAR(strike.Applied, kMass * 150.0f, 1.0f);
    EXPECT_NEAR(strike.Estimated, strike.Applied, 0.01f * strike.Applied);
}
