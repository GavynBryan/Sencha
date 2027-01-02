// The bodies of one entity that go as one: docs/physics/rigid-bodies.md, "Groups".

#include "LimbedBody.h"

#include <ecs/EntityId.h>
#include <math/Angle.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
const std::array kTwoLimbs{ Limb{ .At = Vec3d(0.5f, 0.0f, 0.0f) }, Limb{ .At = Vec3d(-0.5f, 0.0f, 0.0f) } };

PhysicsBodyId AddLoose(PhysicsWorld& world, const Vec3d& at = Vec3d::Zero())
{
    BodyDesc desc = LooseBox(Vec3d(0.2f, 0.2f, 0.2f), at, 10.0f, PackEntity(EntityId{ 7, 1 }));
    desc.GravityScale = 0.0f;
    return world.AddBody(desc);
}

std::vector<PhysicsBodyId> BodiesOf(const BodyGroup& group)
{
    std::vector<PhysicsBodyId> bodies;
    for (const PhysicsBodyId body : group.Bodies())
        bodies.push_back(body);
    return bodies;
}
} // namespace

TEST(BodyGroup, ItIsAnsweredLeaderFirstWhicheverOfItsBodiesIsAskedAfter)
{
    PhysicsWorld world;
    const PhysicsBodyId alone = AddLoose(world, Vec3d(9.0f, 0.0f, 0.0f));
    const LimbedBody made = GiveLimbs(world, AddLoose(world), kTwoLimbs);
    for (const PhysicsBodyId body : made.All())
        EXPECT_EQ(BodiesOf(world.GroupOfBody(body)), made.All());
    EXPECT_EQ(BodiesOf(world.GroupOfBody(alone)), std::vector{ alone });
    EXPECT_EQ(world.BodyGroupCount(), 1u);
}

TEST(BodyGroup, ABodyThatIsRemovedIsOfNoGroupAnyMore)
{
    PhysicsWorld world;
    const LimbedBody made = GiveLimbs(world, AddLoose(world), kTwoLimbs);
    world.RemoveBody(made.Limbs[0]);
    EXPECT_EQ(BodiesOf(world.GroupOfBody(made.Body)), (std::vector{ made.Body, made.Limbs[1] }));
    EXPECT_EQ(BodiesOf(world.GroupOfBody(made.Limbs[0])), std::vector{ made.Limbs[0] });
}

TEST(BodyGroup, WithoutItsLeaderEachIsOnItsOwnAndMayBeGroupedAgain)
{
    PhysicsWorld world;
    const LimbedBody made = GiveLimbs(world, AddLoose(world), kTwoLimbs);
    world.RemoveBody(made.Body);
    EXPECT_EQ(world.BodyGroupCount(), 0u);
    EXPECT_EQ(BodiesOf(world.GroupOfBody(made.Limbs[1])), std::vector{ made.Limbs[1] });
    EXPECT_TRUE(world.GroupBodies({ .Leader = made.Limbs[1], .Others = std::span(made.Limbs).first(1) }));
    EXPECT_EQ(world.GroupOfBody(made.Limbs[0]).Leader, made.Limbs[1]);
}

TEST(BodyGroup, OneOfMoreThanItMayHoldIsRefusedWholeAndCounted)
{
    for (const std::size_t count : { BodyGroup::MaxBodies, BodyGroup::MaxBodies + 1 })
    {
        PhysicsWorld world;
        std::vector<PhysicsBodyId> bodies;
        for (std::size_t body = 0; body < count; ++body)
            bodies.push_back(AddLoose(world, Vec3d(static_cast<float>(body), 0.0f, 0.0f)));
        const bool fits = count <= BodyGroup::MaxBodies;
        EXPECT_EQ(world.GroupBodies({ .Leader = bodies[0], .Others = std::span(bodies).subspan(1) }), fits);
        EXPECT_EQ(world.GroupOfBody(bodies[0]).Size(), fits ? count : 1u);
        EXPECT_EQ(world.GetCapacityFailures().GroupsRefused, fits ? 0u : 1u);
    }
}

TEST(BodyGroup, OnlyWhatTiesItToSomethingElseHoldsIt)
{
    PhysicsWorld world;
    const LimbedBody made = GiveLimbs(world, AddLoose(world), kTwoLimbs);
    for (const PhysicsBodyId body : made.All())
        EXPECT_FALSE(world.IsHeld(body));
    const LimbedBody apart = GiveLimbs(world, AddLoose(world, Vec3d(5.0f, 0.0f, 0.0f)), kTwoLimbs, false);
    for (const PhysicsBodyId body : apart.All())
        EXPECT_TRUE(world.IsHeld(body)) << "each is a body of its own here";

    (void)world.AddDistanceConstraint({ .A = made.Limbs[1], .B = JointEnd::World(), .MaxDistance = 20.0f });
    for (const PhysicsBodyId body : made.All())
        EXPECT_TRUE(world.IsHeld(body));
}

// Turning about its middle, so that each joint carries a steady load which turns with it.
TEST(BodyGroup, PutElsewhereAndTurnedItGoesOnAsItWas)
{
    PhysicsWorld stays;
    PhysicsWorld goes;
    const Vec3d spin(0.0f, 0.0f, 12.0f);
    const auto made = [&](PhysicsWorld& world) {
        const PhysicsBodyId body = AddLoose(world);
        world.SetAngularVelocity(body, spin);
        return GiveLimbs(world, body, kTwoLimbs);
    };
    const LimbedBody still = made(stays);
    const LimbedBody moved = made(goes);
    const auto step = [&] {
        stays.Step(1.0f / 60.0f);
        goes.Step(1.0f / 60.0f);
    };
    for (int tick = 0; tick < 60; ++tick)
        step();

    const Transform3f through{ Vec3d(30.0f, 4.0f, -8.0f), Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)), Vec3d::One() };
    const BodyTransform pose = goes.GetBodyTransform(moved.Body);
    goes.TeleportGroup(moved.Body, { through.TransformPoint(pose.Position), through.Rotation * pose.Rotation },
                       through.Rotation.RotateVector(goes.GetLinearVelocity(moved.Body)),
                       through.Rotation.RotateVector(goes.GetAngularVelocity(moved.Body)));
    EXPECT_LT(moved.WidestJoint(goes), still.WidestJoint(stays) + 1.0e-4f);
    for (int tick = 0; tick < 30; ++tick)
    {
        step();
        SCOPED_TRACE(tick);
        EXPECT_LT(moved.WidestJoint(goes), still.WidestJoint(stays) + 1.0e-3f);
        for (std::size_t body = 0; body < moved.All().size(); ++body)
        {
            const Vec3d expected = through.Rotation.RotateVector(stays.GetLinearVelocity(still.All()[body]));
            EXPECT_LT((goes.GetLinearVelocity(moved.All()[body]) - expected).Magnitude(), 0.05f) << body;
        }
    }
}

TEST(BodyGroup, ADrivenPoseThatTakesItsLeaderElsewhereTakesAllOfIt)
{
    PhysicsWorld world;
    const LimbedBody made = GiveLimbs(world, AddLoose(world), kTwoLimbs);
    DrivenPoseConstraintDesc hold;
    hold.Follower = made.Body;
    hold.LinearDrive = { PoseDriveResponse::Spring, 6.0f, 1.0f, 1000.0f };
    hold.AngularDrive = { PoseDriveResponse::Spring, 6.0f, 1.0f, 1000.0f };
    const PhysicsConstraintId held = world.AddDrivenPoseConstraint(hold);
    const BodyTransform there{ Vec3d(20.0f, 3.0f, -5.0f), Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)) };
    world.SetDrivenPoseTarget(held, { .WorldFrame = there, .Teleported = true });
    world.Step(1.0f / 60.0f);
    EXPECT_LT(made.WidestJoint(world), 1.0e-3f);
    EXPECT_LT(Vec3d::Distance(world.GetBodyTransform(made.Limbs[0]).Position, there.Position + Vec3d(0.0f, 0.0f, -0.5f)), 0.01f);
}
