// The driven pose's springs and limits, what it reports of its load, and that what it is made
// of is nowhere to be found (docs/physics/rigid-bodies.md, "Driven poses").

#include "BodyTrace.h"
#include "ContactScene.h"

#include <physics/PhysicsQueries.h>
#include <physics/SensorOverlaps.h>

#include <gtest/gtest.h>

#include <numbers>

namespace
{
using namespace ContactScene;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr Vec3d kAt(0.0f, 5.0f, 0.0f);
constexpr EntityId kZone{ 9, 1 };

BodyDesc CrateOf(float mass, const Vec3d& at = kAt)
{
    BodyDesc desc = Crate(at);
    desc.Mass = mass;
    return desc;
}

DrivenPoseConstraintDesc Held(PhysicsBodyId follower, PoseDriveResponse response, float hertz = 0.0f,
                              float damping = 1.0f)
{
    DrivenPoseConstraintDesc desc;
    desc.Follower = follower;
    desc.LinearDrive.Response = desc.AngularDrive.Response = response;
    desc.LinearDrive.FrequencyHz = desc.AngularDrive.FrequencyHz = hertz;
    desc.LinearDrive.DampingRatio = desc.AngularDrive.DampingRatio = damping;
    return desc;
}

void Follow(PhysicsWorld& world, PhysicsConstraintId held, const DrivenPoseTarget& target, int ticks = 1,
            int collisionSteps = 1)
{
    for (int tick = 0; tick < ticks; ++tick)
    {
        world.SetDrivenPoseTarget(held, target);
        world.Step(kDt, collisionSteps);
    }
}

DrivenPoseTarget Resting(const Vec3d& at, const Quatf& rotation = Quatf::Identity())
{
    return { .WorldFrame = { at, rotation } };
}

Quatf Yaw(float radians)
{
    return Quatf::FromAxisAngle(Vec3d::Up(), radians);
}

// Seconds from one crossing of the target to the next but one, as a crate a little off its
// target swings about it.
float LinearPeriod(float mass, float hertz)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(CrateOf(mass));
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, hertz, 0.0f));
    std::vector<int> crossings;
    float before = 1.0f;
    for (int tick = 0; tick < 240 && crossings.size() < 3; ++tick)
    {
        Follow(world, held, Resting(kAt - Vec3d(0.2f, 0.0f, 0.0f)));
        const float off = world.GetBodyTransform(crate).Position.X + 0.2f;
        if (before * off < 0.0f)
            crossings.push_back(tick);
        before = off;
    }
    return crossings.size() == 3 ? static_cast<float>(crossings[2] - crossings[0]) * kDt : 0.0f;
}
} // namespace

TEST(PoseDrive, ASpringSwingsAtItsFrequencyWhateverTheMass)
{
    for (const float mass : { 1.0f, 30.0f, 400.0f })
    {
        EXPECT_NEAR(LinearPeriod(mass, 1.0f), 1.0f, 0.05f) << mass;
        EXPECT_NEAR(LinearPeriod(mass, 2.0f), 0.5f, 0.04f) << mass;
    }
}

TEST(PoseDrive, ASpringSettlesOnItsTargetAtTheDampingAskedFor)
{
    for (const float mass : { 1.0f, 400.0f })
        for (const float damping : { 0.2f, 1.0f })
        {
            PhysicsWorld world(Weightless());
            const PhysicsBodyId crate = world.AddBody(CrateOf(mass));
            const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 2.0f, damping));
            const Quatf turned = Yaw(0.5f);
            float past = 0.0f;
            float pastTurn = 0.0f;
            for (int tick = 0; tick < 240; ++tick)
            {
                // In quarter steps: a whole one adds a tenth of damping of its own at this frequency.
                Follow(world, held, Resting(kAt + Vec3d(1.0f, 0.0f, 0.0f), turned), 1, 4);
                const BodyTransform pose = world.GetBodyTransform(crate);
                past = std::max(past, pose.Position.X - 1.0f);
                pastTurn = std::max(pastTurn, 2.0f * std::asin(pose.Rotation.Y) - 0.5f);
            }
            EXPECT_LT((world.GetBodyTransform(crate).Position - kAt - Vec3d(1.0f, 0.0f, 0.0f)).Magnitude(), 1e-3f);
            EXPECT_LT(AngleBetween(world.GetBodyTransform(crate).Rotation, turned), 2e-3f);
            // A fifth of critical goes past by about half of where it began; critical does not.
            const bool overshoots = damping < 1.0f;
            EXPECT_NEAR(past, overshoots ? 0.5f : 0.0f, overshoots ? 0.08f : 1e-3f) << mass;
            EXPECT_NEAR(pastTurn, overshoots ? 0.25f : 0.0f, overshoots ? 0.05f : 2e-3f) << mass;
        }
}

TEST(PoseDrive, ASpringRestsBelowItsTargetByWhatTheWeightStretchesIt)
{
    for (const float mass : { 1.0f, 80.0f })
    {
        PhysicsWorld world;
        const PhysicsBodyId crate = world.AddBody(CrateOf(mass));
        const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 2.0f));
        Follow(world, held, Resting(kAt), 240);
        const float stiffness = (4.0f * kPi) * (4.0f * kPi);
        EXPECT_NEAR(kAt.Y - Height(world, crate), 9.81f / stiffness, 1e-3f);
    }
}

TEST(PoseDrive, AForceLimitHoldsOnlyWhatItCan)
{
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
    {
        PhysicsWorld world;
        const PhysicsBodyId light = world.AddBody(CrateOf(9.0f));
        const PhysicsBodyId heavy = world.AddBody(CrateOf(11.0f, kAt + Vec3d(5.0f, 0.0f, 0.0f)));
        DrivenPoseConstraintDesc desc = Held(light, response, 5.0f);
        desc.LinearDrive.MaxForce = 98.1f;
        const auto holdsLight = world.AddDrivenPoseConstraint(desc);
        desc.Follower = heavy;
        const auto holdsHeavy = world.AddDrivenPoseConstraint(desc);
        for (int tick = 0; tick < 60; ++tick)
        {
            world.SetDrivenPoseTarget(holdsLight, Resting(kAt));
            Follow(world, holdsHeavy, Resting(kAt + Vec3d(5.0f, 0.0f, 0.0f)));
        }
        EXPECT_NEAR(Height(world, light), kAt.Y, 0.02f);
        // The eleventh kilogram alone pulls it down, and a spring gives a little before it pulls its most.
        const float fallen = kAt.Y - Height(world, heavy);
        EXPECT_NEAR(fallen, 0.5f * 9.81f / 11.0f, response == PoseDriveResponse::Locked ? 0.02f : 0.08f);
        EXPECT_NEAR(world.GetConstraintTelemetry(holdsHeavy).Force, 98.1f, 0.1f);
    }
}

TEST(PoseDrive, ATorqueLimitTurnsNoFasterThanItCan)
{
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
    {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId crate = world.AddBody(CrateOf(6.0f));
        DrivenPoseConstraintDesc desc = Held(crate, response, 5.0f);
        desc.AngularDrive.MaxTorque = 2.0f;
        const auto held = world.AddDrivenPoseConstraint(desc);
        Follow(world, held, Resting(kAt, Yaw(2.0f)), 10);
        // A six-kilogram cube of a metre has an inertia of one.
        EXPECT_NEAR(world.GetAngularVelocity(crate).Y, 2.0f * 10.0f * kDt, 1e-3f);
        EXPECT_NEAR(world.GetConstraintTelemetry(held).Torque, 2.0f, 1e-2f);
    }
}

TEST(PoseDrive, ATargetThatMovesIsFollowedWithoutTrailing)
{
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
        for (const int collisionSteps : { 1, 4 })
        {
            PhysicsWorld world(Weightless());
            const PhysicsBodyId crate = world.AddBody(CrateOf(30.0f));
            const auto held = world.AddDrivenPoseConstraint(Held(crate, response, 4.0f));
            const Vec3d velocity(5.0f, 0.0f, 2.0f);
            const float spin = 1.5f;
            Vec3d at = kAt;
            float turn = 0.0f;
            for (int tick = 0; tick < 180; ++tick)
            {
                DrivenPoseTarget target = Resting(at, Yaw(turn));
                target.LinearVelocity = velocity;
                target.AngularVelocity = Vec3d(0.0f, spin, 0.0f);
                Follow(world, held, target, 1, collisionSteps);
                at = at + velocity * kDt;
                turn += spin * kDt;
            }
            EXPECT_LT((world.GetBodyTransform(crate).Position - at).Magnitude(), 2e-3f);
            EXPECT_LT(AngleBetween(world.GetBodyTransform(crate).Rotation, Yaw(turn)), 3e-3f);
        }
}

TEST(PoseDrive, TheForceReportedIsTheWeightHung)
{
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
        for (const int collisionSteps : { 1, 4 })
        {
            PhysicsWorld world;
            const PhysicsBodyId crate = world.AddBody(CrateOf(40.0f));
            const auto held = world.AddDrivenPoseConstraint(Held(crate, response, 4.0f));
            Follow(world, held, Resting(kAt), 120, collisionSteps);
            EXPECT_NEAR(world.GetConstraintTelemetry(held).Force, 40.0f * 9.81f, 0.5f);
            EXPECT_NEAR(world.GetConstraintTelemetry(held).Torque, 0.0f, 0.1f);
        }
}

TEST(PoseDrive, WhatItIsMadeOfIsNowhereToBeFound)
{
    PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Zero(), .MaxBodies = 2 });
    BodyDesc sensor = Solid(kZone, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f)),
                            kAt + Vec3d(10.0f, 0.0f, 0.0f));
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    ASSERT_TRUE(world.AddBody(sensor).IsValid());
    const PhysicsBodyId crate = world.AddBody(CrateOf(1.0f));
    const std::uint32_t bodies = world.BodyCount();
    // Too weak to bring the crate, so the target and the follower stay apart.
    DrivenPoseConstraintDesc desc = Held(crate, PoseDriveResponse::Spring, 2.0f);
    desc.LinearDrive.MaxForce = 0.0f;
    const auto held = world.AddDrivenPoseConstraint(desc);
    ASSERT_TRUE(held.IsValid()) << "the world is full, and a driven pose needs no place in it";
    const Vec3d target = kAt + Vec3d(10.0f, 0.0f, 0.0f);

    SensorOverlaps overlaps;
    std::vector<EntityId> found;
    for (int tick = 0; tick < 10; ++tick)
    {
        Follow(world, held, Resting(target));
        EXPECT_TRUE(world.ContactEvents().empty());
        overlaps.Begin();
        world.ObserveSensors(overlaps);
        ASSERT_TRUE(overlaps.Commit(static_cast<std::uint64_t>(tick)));
        EXPECT_TRUE(overlaps.Pairs().empty());
        const PhysicsQueries queries(world);
        queries.OverlapShape(CollisionShape::MakeSphere(3.0f), kAt, Quatf::Identity(), found);
        EXPECT_EQ(found, std::vector{ kMover });
        queries.OverlapShape(CollisionShape::MakeSphere(1.0f), target, Quatf::Identity(), found);
        EXPECT_EQ(found, std::vector{ kZone });
        EXPECT_EQ(queries.Raycast(kAt + Vec3d(0.0f, 4.0f, 0.0f), Vec3d::Down(), 8.0f).Entity, kMover);
    }
    EXPECT_EQ(world.BodyCount(), bodies);
    EXPECT_EQ(world.GetCapacityFailures().BodiesRefused, 0u);
    world.RemoveConstraint(held);
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

TEST(PoseDrive, AFollowerLetGoKeepsItsMotion)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(CrateOf(5.0f));
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 4.0f));
    for (int tick = 0; tick < 30; ++tick)
    {
        DrivenPoseTarget target = Resting(kAt + Vec3d(0.05f, 0.0f, 0.0f) * static_cast<float>(tick));
        target.LinearVelocity = Vec3d(3.0f, 0.0f, 0.0f);
        Follow(world, held, target);
    }
    const Vec3d before = world.GetLinearVelocity(crate);
    world.RemoveConstraint(held);
    StepTimes(world, 30);
    EXPECT_LT((world.GetLinearVelocity(crate) - before).Magnitude(), 1e-4f);
}

TEST(PoseDrive, TwoFollowersLeaningOnEachOtherGiveOneTraceHoweverTheyWereMade)
{
    const auto trace = [](bool swapped) {
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        const PhysicsBodyId crates[] = { world.AddBody(CrateOf(5.0f, Vec3d(-0.45f, 1.0f, 0.1f))),
                                         world.AddBody(CrateOf(20.0f, Vec3d(0.55f, 1.0f, 0.0f))) };
        // One of them is held twice, by poses that disagree, so the order decides where it goes.
        std::vector<PhysicsConstraintId> held(3);
        const int forward[] = { 0, 1, 2 };
        const int backward[] = { 2, 1, 0 };
        for (const int index : swapped ? backward : forward)
        {
            DrivenPoseConstraintDesc desc = Held(crates[index % 2], PoseDriveResponse::Spring, 6.0f);
            desc.LinearDrive.MaxForce = 400.0f;
            held[static_cast<std::size_t>(index)] = world.AddDrivenPoseConstraint(desc);
        }
        world.OrderConstraints(held);
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 120; ++tick)
        {
            world.SetDrivenPoseTarget(held[0], Resting(Vec3d(0.2f, 1.5f, 0.0f), Yaw(0.3f)));
            world.SetDrivenPoseTarget(held[1], Resting(Vec3d(-0.2f, 1.4f, 0.0f), Yaw(-0.8f)));
            world.SetDrivenPoseTarget(held[2], Resting(Vec3d(0.4f, 1.1f, 0.3f)));
            world.Step(kDt);
            HashBodies(hash, world, crates);
        }
        return hash;
    };
    EXPECT_EQ(trace(false), trace(false));
    EXPECT_EQ(trace(false), trace(true));
}

TEST(PoseDrive, ATargetMayBeAnywhereByTheNextStep)
{
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
    {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId crate = world.AddBody(CrateOf(20.0f));
        const auto held = world.AddDrivenPoseConstraint(Held(crate, response, 4.0f));
        // Faster than any body may go or turn.
        Follow(world, held, { .WorldFrame = { kAt, Quatf::Identity() },
                              .LinearVelocity = Vec3d(0.0f, 0.0f, -600.0f),
                              .AngularVelocity = Vec3d::Up() * 190.0f });
        const Vec3d there = kAt - Vec3d(0.0f, 0.0f, 600.0f * kDt);
        Follow(world, held, Resting(there, Yaw(190.0f * kDt)), 120);
        EXPECT_LT((world.GetBodyTransform(crate).Position - there).Magnitude(), 0.01f);
        EXPECT_LT(world.GetAngularVelocity(crate).Magnitude(), 0.01f);
    }
}
