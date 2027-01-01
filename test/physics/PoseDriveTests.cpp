// The driven pose's springs and limits, what it reports of its load, and that what it is made
// of is nowhere to be found (docs/physics/rigid-bodies.md, "Driven poses").

#include "BodyTrace.h"
#include "ContactScene.h"

#include <physics/PhysicsQueries.h>
#include <physics/SensorOverlaps.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <utility>
#include <vector>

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

// Pulled as hard as it may be, toward a target along the first of the axes its limit is named along.
TEST(PoseDrive, AForceLimitIsAlongTheAxesItsTargetNames)
{
    constexpr float kMass = 10.0f;
    constexpr float kLimit = 60.0f;
    constexpr int kTicks = 10;
    const auto speedAfter = [](PoseDriveResponse response, const Quatf& toward, const Quatf& axes) {
        PhysicsWorld world(Weightless());
        BodyDesc desc = CrateOf(kMass);
        desc.Rotation = toward;
        const PhysicsBodyId crate = world.AddBody(desc);
        DrivenPoseConstraintDesc hold = Held(crate, response, 5.0f);
        hold.LinearDrive.MaxForce = kLimit;
        const auto held = world.AddDrivenPoseConstraint(hold);
        DrivenPoseTarget target = Resting(kAt + toward.RotateVector(Vec3d(3.0f, 0.0f, 0.0f)), toward);
        target.LimitAxes = axes;
        Follow(world, held, target, kTicks);
        EXPECT_LT(AngleBetween(world.GetBodyTransform(crate).Rotation, toward), 1e-3f);
        return toward.Conjugate().RotateVector(world.GetLinearVelocity(crate));
    };
    const float asFastAsItsLimit = kLimit / kMass * static_cast<float>(kTicks) * kDt;
    for (const PoseDriveResponse response : { PoseDriveResponse::Locked, PoseDriveResponse::Spring })
        for (const Vec3d& degrees : { Vec3d(0.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, 90.0f), Vec3d(0.0f, 45.0f, 0.0f),
                                      Vec3d(37.0f, 71.0f, -112.0f) })
        {
            const Quatf turn = Quatf::FromPitchYawRollDegrees(degrees);
            const Vec3d speed = speedAfter(response, turn, turn);
            EXPECT_NEAR(speed.X, asFastAsItsLimit, 2e-3f) << degrees;
            EXPECT_LT(Vec3d(0.0f, speed.Y, speed.Z).Magnitude(), 2e-3f) << degrees;
        }
    EXPECT_GT(speedAfter(PoseDriveResponse::Spring, Yaw(kPi / 4.0f), Quatf::Identity()).X, 1.3f * asFastAsItsLimit)
        << "between two axes the World's would allow more";
}

// What the motors pushed along the old axes in the step before is on them as the step begins, and is solved away in it.
TEST(PoseDrive, TurningTheAxesOfItsLimitPushesNothingAside)
{
    for (const Vec3d& degrees : { Vec3d(0.0f, 0.0f, 90.0f), Vec3d(180.0f, 0.0f, 0.0f), Vec3d(37.0f, 71.0f, -112.0f) })
    {
        PhysicsWorld world;
        const PhysicsBodyId crate = world.AddBody(CrateOf(80.0f));
        DrivenPoseConstraintDesc hold = Held(crate, PoseDriveResponse::Spring, 5.0f);
        hold.LinearDrive.MaxForce = 1500.0f;
        const auto held = world.AddDrivenPoseConstraint(hold);
        DrivenPoseTarget target = Resting(kAt);
        Follow(world, held, target, 240);
        target.LimitAxes = Quatf::FromPitchYawRollDegrees(degrees);
        for (int tick = 0; tick < 3; ++tick)
        {
            Follow(world, held, target);
            EXPECT_LT(world.GetLinearVelocity(crate).Magnitude(), 1e-5f) << degrees << " " << tick;
        }
    }
}

// It hangs from less than it weighs and sinks. Each of these turns leaves one of the three axes up and down.
TEST(PoseDrive, TurningTheAxesOfALimitItIsAtLeavesItSinkingStraightDownAsFast)
{
    constexpr float kMass = 80.0f;
    constexpr float kLimit = 600.0f;
    for (const Vec3d& degrees : { Vec3d(0.0f, 0.0f, 90.0f), Vec3d(180.0f, 0.0f, 0.0f), Vec3d(0.0f, 45.0f, 0.0f) })
    {
        PhysicsWorld world;
        const PhysicsBodyId crate = world.AddBody(CrateOf(kMass));
        DrivenPoseConstraintDesc hold = Held(crate, PoseDriveResponse::Spring, 5.0f);
        hold.LinearDrive.MaxForce = kLimit;
        const auto held = world.AddDrivenPoseConstraint(hold);
        DrivenPoseTarget target = Resting(kAt);
        Follow(world, held, target, 30);
        const float before = world.GetLinearVelocity(crate).Y;
        ASSERT_LT(before, -0.5f) << "the limit is reached";
        target.LimitAxes = Quatf::FromPitchYawRollDegrees(degrees);
        for (int tick = 1; tick <= 3; ++tick)
        {
            Follow(world, held, target);
            const Vec3d speed = world.GetLinearVelocity(crate);
            const float asFastAsBefore = before - (9.81f - kLimit / kMass) * kDt * static_cast<float>(tick);
            EXPECT_NEAR(speed.Y, asFastAsBefore, 5e-3f) << degrees << " " << tick;
            EXPECT_LT(Vec3d(speed.X, 0.0f, speed.Z).Magnitude(), 1e-4f) << degrees << " " << tick;
        }
    }
}

#if !defined(NDEBUG) && GTEST_HAS_DEATH_TEST
TEST(PoseDrive, AxesThatAreNoTurnAreCaught)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(CrateOf(1.0f));
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 5.0f));
    DrivenPoseTarget target = Resting(kAt);
    target.LimitAxes = { 0.0f, 0.0f, 0.0f, 0.5f };
    EXPECT_DEATH(world.SetDrivenPoseTarget(held, target), "length one");
}
#endif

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
        for (const auto& [collisionSteps, axes] :
             { std::pair(1, Quatf::Identity()), std::pair(4, Quatf::Identity()),
               std::pair(3, Quatf::FromPitchYawRollDegrees(Vec3d(37.0f, 71.0f, -112.0f))) })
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
                target.LimitAxes = axes;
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

namespace
{
// A tenth of a metre thick, across the way to a target 40 m off.
constexpr float kWallAt = 20.0f;

PhysicsBodyId ThinWall(PhysicsWorld& world)
{
    return world.AddBody(Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(10.0f, 10.0f, 0.05f)),
                               kAt - Vec3d(0.0f, 0.0f, kWallAt)));
}

struct Trip
{
    float Fastest = 0.0f;
    float Nearest = 0.0f; // to the far side, as a z the follower's middle reached
    Vec3d Rests = Vec3d::Zero();
};

// A crate with no limit on its spring, sent for a target 40 m off, swept as a carried body is.
Trip FarTrip(bool wall, float hertz, float damping)
{
    PhysicsWorld world(Weightless());
    if (wall)
        (void)ThinWall(world);
    const PhysicsBodyId crate = world.AddBody(CrateOf(20.0f));
    world.SetMotionQuality(crate, BodyMotionQuality::Swept);
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, hertz, damping));
    Trip trip{ .Nearest = kAt.Z };
    for (int tick = 0; tick < 480; ++tick)
    {
        Follow(world, held, Resting(kAt - Vec3d(0.0f, 0.0f, 40.0f)));
        trip.Fastest = std::max(trip.Fastest, world.GetLinearVelocity(crate).Magnitude());
        trip.Nearest = std::min(trip.Nearest, world.GetBodyTransform(crate).Position.Z);
    }
    trip.Rests = world.GetBodyTransform(crate).Position;
    return trip;
}
} // namespace

TEST(PoseDrive, ATargetFarOffIsClosedOnNoFasterThanTheCap)
{
    const float cap = PhysicsWorldConfig{}.MaxDriveClosingSpeed;
    for (const float damping : { 1.0f, 2.0f })
    {
        const Trip clear = FarTrip(false, 5.0f, damping);
        EXPECT_LE(clear.Fastest, cap) << damping;
        EXPECT_GT(clear.Fastest, 0.5f * cap) << "it still goes at what the cap allows";
        EXPECT_LT((clear.Rests - (kAt - Vec3d(0.0f, 0.0f, 40.0f))).Magnitude(), 0.01f) << damping;
    }
}

TEST(PoseDrive, ATargetBeyondAThinWallDoesNotTakeTheFollowerThroughIt)
{
    const Trip walled = FarTrip(true, 5.0f, 1.0f);
    EXPECT_LE(walled.Fastest, PhysicsWorldConfig{}.MaxDriveClosingSpeed);
    EXPECT_GT(walled.Nearest, kAt.Z - kWallAt) << "the crate stays on the near side";
    EXPECT_GT(walled.Rests.Z, kAt.Z - kWallAt);
}

namespace
{
// What carrying asks of a spring: a crate taken from the floor, then walked off at 5 m/s, then turned
// half a revolution in 0.3 s, under the limits a carry has by default.
std::uint64_t CarriedLikeA(const PhysicsWorldConfig& config)
{
    PhysicsWorld world(config);
    (void)world.AddBody(Ground());
    std::vector<PhysicsBodyId> crates;
    std::vector<PhysicsConstraintId> held;
    for (const float mass : { 5.0f, 30.0f, 80.0f })
    {
        const Vec3d at(10.0f * static_cast<float>(crates.size()), 0.5f, 0.0f);
        crates.push_back(world.AddBody(CrateOf(mass, at)));
        DrivenPoseConstraintDesc desc = Held(crates.back(), PoseDriveResponse::Spring, 5.0f);
        desc.LinearDrive.MaxForce = 1500.0f;
        desc.AngularDrive.MaxTorque = 200.0f;
        held.push_back(world.AddDrivenPoseConstraint(desc));
    }
    std::uint64_t hash = kFnv1aOffsetBasis;
    float yaw = 0.0f;
    float walked = 0.0f;
    constexpr float kTurnSeconds = 0.3f;
    for (int tick = 0; tick < 300; ++tick)
    {
        const bool walking = tick >= 60;
        const bool turning = tick >= 150 && tick < 150 + static_cast<int>(kTurnSeconds / kDt);
        const float spin = turning ? kPi / kTurnSeconds : 0.0f;
        for (std::size_t crate = 0; crate < crates.size(); ++crate)
        {
            DrivenPoseTarget target = Resting(Vec3d(10.0f * static_cast<float>(crate), 1.5f, -1.0f - walked), Yaw(yaw));
            target.LinearVelocity = Vec3d(0.0f, 0.0f, walking ? -5.0f : 0.0f);
            target.AngularVelocity = Vec3d::Up() * spin;
            world.SetDrivenPoseTarget(held[crate], target);
        }
        world.Step(kDt);
        walked += walking ? 5.0f * kDt : 0.0f;
        yaw += spin * kDt;
        HashBodies(hash, world, crates);
    }
    return hash;
}
} // namespace

TEST(PoseDrive, TheCapLeavesWhatACarryDoesAsItWas)
{
    const PhysicsWorldConfig uncapped{ .MaxDriveClosingSpeed = 1e9f, .MaxDriveClosingAngularSpeed = 1e9f };
    EXPECT_EQ(CarriedLikeA({}), CarriedLikeA(uncapped));
}

TEST(PoseDrive, AFollowerHeldStillStaysAwake)
{
    PhysicsWorld world;
    const PhysicsBodyId crate = world.AddBody(CrateOf(10.0f));
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 5.0f));
    for (int tick = 0; tick < 300; ++tick)
    {
        Follow(world, held, Resting(kAt));
        ASSERT_TRUE(world.IsBodyActive(crate)) << tick;
    }
}

TEST(PoseDrive, ListingADrivenPoseAmongJointsChangesNoOrder)
{
    const auto trace = [](bool listsThePose) {
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        const PhysicsBodyId crate = world.AddBody(CrateOf(10.0f, Vec3d(0.0f, 2.0f, 0.0f)));
        const PhysicsBodyId other = world.AddBody(CrateOf(10.0f, Vec3d(2.0f, 2.0f, 0.0f)));
        const PhysicsBodyId bodies[] = { crate, other };
        // Two joints and a pose pulling on one body, so which is solved first decides where it goes.
        const PhysicsConstraintId joints[] = {
            world.AddFixedConstraint({ .A = JointEnd::World(), .B = crate, .BInA = world.GetBodyTransform(crate) }),
            world.AddFixedConstraint({ .A = crate, .B = other, .BInA = { Vec3d(2.0f, 0.0f, 0.0f), Quatf::Identity() } }),
        };
        const PhysicsConstraintId pose = world.AddDrivenPoseConstraint(Held(other, PoseDriveResponse::Spring, 3.0f));
        const PhysicsConstraintId listed[] = { pose, joints[1], joints[0] };
        const PhysicsConstraintId onlyJoints[] = { joints[1], joints[0] };
        if (listsThePose)
            world.OrderConstraints(listed);
        else
            world.OrderConstraints(onlyJoints);
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 120; ++tick)
        {
            world.SetDrivenPoseTarget(pose, Resting(Vec3d(2.0f, 3.0f, 1.0f), Yaw(0.6f)));
            world.Step(kDt);
            HashBodies(hash, world, bodies);
        }
        return hash;
    };
    EXPECT_EQ(trace(true), trace(false)) << "a pose is no joint, and keeps its place after all of them";
}

TEST(PoseDrive, ATeardownWhileHoldingFreesEverything)
{
    for (int worlds = 0; worlds < 3; ++worlds)
    {
        PhysicsWorld world;
        const PhysicsBodyId crate = world.AddBody(CrateOf(10.0f));
        const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 5.0f));
        Follow(world, held, Resting(kAt), 5);
        if (worlds == 1)
            world.RemoveConstraint(held);
        if (worlds == 2)
        {
            PhysicsWorld moved(std::move(world));
            Follow(moved, held, Resting(kAt), 5);
        }
    }
    SUCCEED() << "nothing freed a body of a world already gone, which a sanitizer would say";
}

TEST(PoseDrive, AStepOfZeroSecondsMovesNothingAndTheNextOneGoesOn)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(CrateOf(10.0f));
    const auto held = world.AddDrivenPoseConstraint(Held(crate, PoseDriveResponse::Spring, 5.0f));
    const Vec3d target = kAt + Vec3d(2.0f, 0.0f, 0.0f);
    Follow(world, held, Resting(target), 10);
    const BodyTransform before = world.GetBodyTransform(crate);
    world.SetDrivenPoseTarget(held, Resting(target));
    world.Step(0.0f);
    EXPECT_EQ(world.GetBodyTransform(crate).Position, before.Position);
    EXPECT_EQ(world.GetBodyTransform(crate).Rotation, before.Rotation);
    EXPECT_EQ(world.StaleRefreshCount(), 0u);
    Follow(world, held, Resting(target), 120);
    EXPECT_LT((world.GetBodyTransform(crate).Position - target).Magnitude(), 0.01f);
}
