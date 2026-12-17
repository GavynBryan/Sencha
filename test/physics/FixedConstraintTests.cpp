// A joint that holds one body at a pose in another's frame.

#include "ContactScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
using namespace ContactScene;

constexpr EntityId kOther{ 3, 1 };
const BodyTransform kBeside{ Vec3d(1.5f, 0.0f, 0.0f), Quatf::Identity() };
// A quarter turn about a tilted axis, off every axis of either body.
const BodyTransform kSkewed{ Vec3d(1.2f, 0.4f, -0.7f),
                             Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, 0.5f).Normalized(), 1.5f) };

void StepTimes(PhysicsWorld& world, int ticks)
{
    for (int tick = 0; tick < ticks; ++tick)
        world.Step(kDt);
}

BodyTransform Compose(const BodyTransform& parent, const BodyTransform& child)
{
    return { parent.Position + parent.Rotation.RotateVector(child.Position), parent.Rotation * child.Rotation };
}

float PositionError(const PhysicsWorld& world, PhysicsBodyId a, PhysicsBodyId b, const BodyTransform& bInA)
{
    return (world.GetBodyTransform(b).Position - Compose(world.GetBodyTransform(a), bInA).Position).Magnitude();
}

float AngleError(const PhysicsWorld& world, PhysicsBodyId a, PhysicsBodyId b, const BodyTransform& bInA)
{
    const Quatf held = Compose(world.GetBodyTransform(a), bInA).Rotation.Normalized();
    const Quatf delta = held.Inverse() * world.GetBodyTransform(b).Rotation;
    return 2.0f * std::asin(std::min(1.0f, Vec3d(delta.X, delta.Y, delta.Z).Magnitude()));
}

BodyDesc At(BodyDesc desc, const BodyTransform& pose)
{
    desc.Position = pose.Position;
    desc.Rotation = pose.Rotation;
    return desc;
}

PhysicsWorldConfig Weightless()
{
    return PhysicsWorldConfig{ .Gravity = Vec3d::Zero() };
}
} // namespace

TEST(FixedConstraint, HoldsTheGivenPoseThroughABlow)
{
    PhysicsWorld world(Weightless());
    const BodyTransform start{ Vec3d(3.0f, 2.0f, 1.0f), Quatf::FromAxisAngle(Vec3d(0.0f, 1.0f, 0.0f), 0.8f) };
    BodyDesc heavy = At(Crate({}), start);
    heavy.Mass = 5.0f;
    // Off its body's origin, so the pose is of the bodies and not of their centres of mass.
    heavy.Shape.Center = Vec3d(0.3f, 0.0f, 0.1f);
    const PhysicsBodyId a = world.AddBody(heavy);
    const PhysicsBodyId b = world.AddBody(At(Crate({}, kOther), Compose(start, kSkewed)));
    world.ExcludePair(a, b);
    const PhysicsConstraintId joint = world.AddFixedConstraint(a, b, kSkewed);
    ASSERT_TRUE(world.IsConstraintValid(joint));
    EXPECT_EQ(world.ConstraintCount(), 1u);

    world.ApplyImpulseAt(b, Vec3d(0.0f, 4.0f, 2.0f), world.GetBodyTransform(b).Position + Vec3d(0.5f, 0.0f, 0.0f));
    for (int tick = 0; tick < 120; ++tick)
    {
        world.Step(kDt);
        ASSERT_LT(PositionError(world, a, b, kSkewed), 0.01f) << tick;
        ASSERT_LT(AngleError(world, a, b, kSkewed), 0.01f) << tick;
    }
    EXPECT_GT(world.GetAngularVelocity(a).Magnitude(), 0.1f) << "the blow on one turned both";
}

TEST(FixedConstraint, BodiesThatStartApartAreBroughtToThePoseWithoutSpeed)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId a = world.AddBody(Crate(Vec3d::Zero()));
    const PhysicsBodyId b = world.AddBody(Crate(Vec3d(3.0f, 0.0f, 0.0f), kOther));
    world.ExcludePair(a, b);
    (void)world.AddFixedConstraint(a, b, kSkewed);
    StepTimes(world, 60);

    EXPECT_LT(PositionError(world, a, b, kSkewed), 1e-3f);
    EXPECT_LT(AngleError(world, a, b, kSkewed), 1e-3f);
    EXPECT_LT(world.GetLinearVelocity(a).Magnitude(), 1e-3f);
    EXPECT_LT(world.GetLinearVelocity(b).Magnitude(), 1e-3f);
    const Vec3d middle = (world.GetBodyTransform(a).Position + world.GetBodyTransform(b).Position) * 0.5f;
    EXPECT_NEAR(middle.X, 1.5f, 0.05f) << "bodies of one mass meet halfway";
}

TEST(FixedConstraint, HangsADynamicBodyFromAStaticOneEitherWayRound)
{
    PhysicsWorld world;
    const PhysicsBodyId wall = world.AddBody(
        Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), Vec3d(0.0f, 5.0f, 0.0f)));
    const PhysicsBodyId first = world.AddBody(Crate(Vec3d(1.5f, 5.0f, 0.0f)));
    const PhysicsBodyId second = world.AddBody(Crate(Vec3d(-1.5f, 5.0f, 0.0f), kOther));
    EXPECT_TRUE(world.AddFixedConstraint(wall, first, kBeside).IsValid());
    EXPECT_TRUE(world.AddFixedConstraint(second, wall, kBeside).IsValid());
    StepTimes(world, 120);

    EXPECT_LT(PositionError(world, wall, first, kBeside), 1e-3f);
    EXPECT_LT(PositionError(world, second, wall, kBeside), 1e-3f);
    EXPECT_EQ(world.GetBodyTransform(wall).Position.Y, 5.0f);
}

TEST(FixedConstraint, AKinematicBodyCarriesTheOther)
{
    PhysicsWorld world;
    const PhysicsBodyId arm = world.AddBody(
        Solid(kGround, BodyMotion::Kinematic, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), Vec3d::Zero()));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(1.5f, 0.0f, 0.0f)));
    (void)world.AddFixedConstraint(arm, crate, kBeside);
    for (int tick = 1; tick <= 120; ++tick)
    {
        const float time = static_cast<float>(tick) * kDt;
        world.MoveKinematicBody(arm, Vec3d(0.0f, 2.0f * time, 0.0f),
                                Quatf::FromAxisAngle(Vec3d(0.0f, 1.0f, 0.0f), time), kDt);
        world.Step(kDt);
        ASSERT_LT(PositionError(world, arm, crate, kBeside), 0.02f) << tick;
    }
    EXPECT_NEAR(world.GetBodyTransform(arm).Position.Y, 4.0f, 1e-3f);
}

TEST(FixedConstraint, JoinedBodiesCollideUnlessExcluded)
{
    // Half inside each other, which a joint and a contact cannot both have.
    const BodyTransform overlapping{ Vec3d(0.5f, 0.0f, 0.0f), Quatf::Identity() };
    const auto events = [&](bool excluded) {
        PhysicsWorld world(Weightless());
        const PhysicsBodyId a = world.AddBody(Crate(Vec3d::Zero()));
        const PhysicsBodyId b = world.AddBody(Crate(overlapping.Position, kOther));
        if (excluded)
            world.ExcludePair(a, b);
        (void)world.AddFixedConstraint(a, b, overlapping);
        const std::vector<ContactEvent> seen = StepEvents(world, 120);
        const float error = PositionError(world, a, b, overlapping);
        if (excluded)
            EXPECT_LT(error, 1e-4f);
        else
            EXPECT_GT(error, 0.1f) << "the contact holds them off the pose";
        return seen.size();
    };
    EXPECT_GT(events(false), 0u);
    EXPECT_EQ(events(true), 0u);
}

TEST(FixedConstraint, JoiningSleepingBodiesWakesThem)
{
    PhysicsWorld world(Weightless());
    BodyDesc sleeper = Crate(Vec3d::Zero());
    sleeper.StartAsleep = true;
    const PhysicsBodyId a = world.AddBody(sleeper);
    sleeper.Position = Vec3d(3.0f, 0.0f, 0.0f);
    const PhysicsBodyId b = world.AddBody(sleeper);
    (void)world.AddFixedConstraint(a, b, kBeside);
    StepTimes(world, 30);
    EXPECT_LT(PositionError(world, a, b, kBeside), 0.01f);
}

TEST(FixedConstraint, RemovingTheJointDropsWhatSleptOnIt)
{
    PhysicsWorld world;
    const PhysicsBodyId wall = world.AddBody(
        Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), Vec3d(0.0f, 5.0f, 0.0f)));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(1.5f, 5.0f, 0.0f)));
    const PhysicsConstraintId joint = world.AddFixedConstraint(wall, crate, kBeside);
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(crate));

    world.RemoveConstraint(joint);
    EXPECT_FALSE(world.IsConstraintValid(joint));
    EXPECT_EQ(world.ConstraintCount(), 0u);
    StepTimes(world, 30);
    EXPECT_LT(world.GetBodyTransform(crate).Position.Y, 4.5f);
    world.RemoveConstraint(joint);
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

TEST(FixedConstraint, RemovingABodyEndsItsJointsAndDropsTheOther)
{
    PhysicsWorld world;
    const BodyTransform farBelow{ Vec3d(0.0f, -4.0f, 0.0f), Quatf::Identity() };
    const PhysicsBodyId hook = world.AddBody(
        Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), Vec3d(0.0f, 9.0f, 0.0f)));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 5.0f, 0.0f)));
    const PhysicsConstraintId joint = world.AddFixedConstraint(hook, crate, farBelow);
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(crate));

    world.RemoveBody(hook);
    EXPECT_FALSE(world.IsConstraintValid(joint));
    EXPECT_EQ(world.ConstraintCount(), 0u);
    StepTimes(world, 30);
    EXPECT_LT(world.GetBodyTransform(crate).Position.Y, 4.5f);
}

TEST(FixedConstraint, SharesSlotsWithTheDrivenPoseButNotItsTargets)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId a = world.AddBody(Crate(Vec3d::Zero()));
    const PhysicsBodyId b = world.AddBody(Crate(kBeside.Position, kOther));
    const PhysicsConstraintId joint = world.AddFixedConstraint(a, b, kBeside);
    world.SetDrivenPoseTarget(joint, DrivenPoseTarget{ .WorldFrame = { Vec3d(9.0f, 9.0f, 9.0f), Quatf::Identity() } });
    world.Step(kDt);
    EXPECT_EQ(world.StaleRefreshCount(), 0u);
    EXPECT_EQ(world.GetConstraintTelemetry(joint).PositionError, 0.0f);
    EXPECT_LT(world.GetBodyTransform(a).Position.Magnitude(), 1e-3f);

    world.RemoveConstraint(joint);
    DrivenPoseConstraintDesc drive;
    drive.Follower = a;
    const PhysicsConstraintId driven = world.AddDrivenPoseConstraint(drive);
    EXPECT_EQ(driven.Index, joint.Index);
    EXPECT_FALSE(world.IsConstraintValid(joint));
    EXPECT_TRUE(world.IsConstraintValid(driven));
    world.RemoveConstraint(joint);
    EXPECT_TRUE(world.IsConstraintValid(driven));
}

// The backend fills a removed joint's place with its last one.
TEST(FixedConstraint, AnotherJointsRemovalDoesNotChangeHowTheRestAreSolved)
{
    const auto run = [](bool jointRemoved) {
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        std::vector<PhysicsBodyId> chain;
        for (std::uint32_t link = 0; link < 5; ++link)
            chain.push_back(world.AddBody(Crate(Vec3d(1.5f * static_cast<float>(link), 2.0f, 0.0f),
                                                EntityId{ 10 + link, 1 })));
        const PhysicsBodyId bystander = world.AddBody(Crate(Vec3d(0.0f, 2.0f, 20.0f), kMover));
        const PhysicsBodyId post = world.AddBody(Solid(kOther, BodyMotion::Static,
                                                       CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)),
                                                       Vec3d(-1.5f, 2.0f, 20.0f)));
        const PhysicsConstraintId unrelated =
            jointRemoved ? world.AddFixedConstraint(post, bystander, kBeside) : PhysicsConstraintId{};
        for (std::size_t link = 1; link < chain.size(); ++link)
            (void)world.AddFixedConstraint(chain[link - 1], chain[link], kBeside);
        world.RemoveConstraint(unrelated);
        world.ApplyImpulse(chain[0], Vec3d(0.0f, 3.0f, 2.0f));
        StepTimes(world, 120);
        std::vector<Vec3d> positions;
        for (const PhysicsBodyId link : chain)
            positions.push_back(world.GetBodyTransform(link).Position);
        return positions;
    };
    EXPECT_EQ(run(false), run(true));
}

TEST(FixedConstraint, RefusesWhatItCannotJoin)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(Ground());
    const PhysicsBodyId lift = world.AddBody(Solid(kOther, BodyMotion::Kinematic, CollisionShape::MakeSphere(0.5f), {}));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 5.0f, 0.0f)));
    const PhysicsBodyId gone = world.AddBody(Crate(Vec3d(0.0f, 9.0f, 0.0f)));
    world.RemoveBody(gone);
    const auto expectRefused = [&world](PhysicsBodyId a, PhysicsBodyId b) {
#ifdef NDEBUG
        EXPECT_FALSE(world.AddFixedConstraint(a, b, kBeside).IsValid());
#else
        EXPECT_DEATH((void)world.AddFixedConstraint(a, b, kBeside), "AddFixedConstraint");
#endif
    };
    expectRefused(floor, lift);
    expectRefused(crate, crate);
    expectRefused(crate, gone);
    expectRefused(PhysicsBodyId{}, crate);
    EXPECT_EQ(world.ConstraintCount(), 0u);
}
