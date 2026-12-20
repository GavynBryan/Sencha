// What every kind of joint does alike (docs/physics/rigid-bodies.md, "Joints").

#include "JointScene.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace
{
using namespace JointScene;

constexpr EntityId kOther{ 3, 1 };
constexpr float kWeight = 10.0f; // newtons on the crate of HangCrate, in Heavy()

PhysicsWorldConfig Heavy()
{
    return PhysicsWorldConfig{ .Gravity = Vec3d(0.0f, -kWeight, 0.0f) };
}

BodyDesc Post(const Vec3d& position, BodyMotion motion = BodyMotion::Static)
{
    return Solid(kGround, motion, CollisionShape::MakeBox(Vec3d(0.1f, 0.1f, 0.1f)), position);
}

class EveryJoint : public testing::TestWithParam<JointKind>
{
};

INSTANTIATE_TEST_SUITE_P(Joints, EveryJoint, testing::ValuesIn(kJointKinds),
                         [](const testing::TestParamInfo<JointKind>& tested) { return std::string(tested.param.Name); });
} // namespace

TEST_P(EveryJoint, HoldsALoadFromAnyHolderInEitherPlace)
{
    enum class HeldBy { World, Static, Kinematic };
    for (const HeldBy by : { HeldBy::World, HeldBy::Static, HeldBy::Kinematic })
        for (const bool loadIsA : { false, true })
        {
            SCOPED_TRACE(testing::Message() << "holder " << static_cast<int>(by) << ", load is A " << loadIsA);
            PhysicsWorld world(Heavy());
            Hang hang{ .LoadIsA = loadIsA };
            if (by != HeldBy::World)
            {
                const BodyTransform pose{ Vec3d(1.0f, 8.0f, 2.0f),
                                          Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, 0.5f).Normalized(), 1.5f) };
                const BodyMotion motion = by == HeldBy::Static ? BodyMotion::Static : BodyMotion::Kinematic;
                hang.Holder = { world.AddBody(At(Post({}, motion), pose)), pose };
            }
            const HungCrate hung = HangCrate(world, GetParam(), hang);
            ASSERT_TRUE(world.IsConstraintValid(hung.Joint));
            EXPECT_EQ(world.ConstraintCount(), 1u);
            StepTimes(world, 120);
            EXPECT_NEAR(Height(world, hung.Crate), kLoadHeight, 0.01f);
        }
}

// Anchors taken from the centre of mass instead would pull both bodies off their poses.
TEST_P(EveryJoint, MeasuresFromTheBodysOriginNotItsCentreOfMass)
{
    for (const auto& [loadIsA, shapeIsOff] : { std::pair{ false, true }, { true, true }, { false, false }, { true, false } })
    {
        SCOPED_TRACE(testing::Message() << loadIsA << shapeIsOff);
        PhysicsWorld world(Weightless());
        const auto add = [&world, shapeIsOff = shapeIsOff](const Vec3d& position, float turn, const Vec3d& centre,
                                                           EntityId entity) {
            End end;
            end.Pose = { position, Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, 0.5f).Normalized(), turn) };
            BodyDesc desc = At(Crate({}, entity), end.Pose);
            (shapeIsOff ? desc.Shape.Center : desc.CenterOfMassOffset) = end.Direction(centre);
            end.Body = world.AddBody(desc);
            return end;
        };
        // Each below its origin in the world, where a wrong anchor stretches a rope rather than
        // slacks it, and not by the same, which would leave two wrong anchors together.
        const Hang hang{
            .Holder = add(Vec3d(1.0f, 9.0f, 2.0f), 1.5f, Vec3d(-0.3f, -0.2f, 0.2f), kOther),
            .Load = add(Vec3d(0.0f, 4.0f, 0.0f), -0.8f, Vec3d(0.2f, -0.6f, 0.1f), kMover),
            .At = Vec3d(0.0f, 5.0f, 0.0f),
            .LoadIsA = loadIsA,
        };
        ASSERT_TRUE(GetParam().Join(world, hang).IsValid());
        StepTimes(world, 60);
        for (const End& end : { hang.Holder, hang.Load })
        {
            const BodyTransform now = world.GetBodyTransform(end.Body);
            EXPECT_LT((now.Position - end.Pose.Position).Magnitude(), 1e-3f);
            EXPECT_LT(AngleBetween(end.Pose.Rotation, now.Rotation), 1e-3f);
        }
    }
}

TEST_P(EveryJoint, MakingItWakesBothBodies)
{
    PhysicsWorld world(Weightless());
    BodyDesc sleeper = Crate(Vec3d(0.0f, 9.0f, 0.0f), kOther);
    sleeper.StartAsleep = true;
    Hang hang;
    hang.Holder = { world.AddBody(sleeper), { sleeper.Position, Quatf::Identity() } };
    sleeper.Position = Vec3d(0.0f, 4.0f, 0.0f);
    hang.Load = { world.AddBody(sleeper), { sleeper.Position, Quatf::Identity() } };
    hang.At = Vec3d(0.0f, 5.0f, 0.0f);
    ASSERT_FALSE(world.IsBodyActive(hang.Holder.Body) || world.IsBodyActive(hang.Load.Body));
    (void)GetParam().Join(world, hang);
    EXPECT_TRUE(world.IsBodyActive(hang.Holder.Body));
    EXPECT_TRUE(world.IsBodyActive(hang.Load.Body));
}

TEST_P(EveryJoint, RemovingItDropsWhatSleptOnIt)
{
    PhysicsWorld world(Heavy());
    const HungCrate hung = HangCrate(world, GetParam());
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(hung.Crate));

    world.RemoveConstraint(hung.Joint);
    EXPECT_FALSE(world.IsConstraintValid(hung.Joint));
    EXPECT_EQ(world.ConstraintCount(), 0u);
    StepTimes(world, 30);
    EXPECT_LT(Height(world, hung.Crate), kLoadHeight - 0.5f);
    EXPECT_TRUE(world.BrokenConstraints().empty()) << "removed, not broken";
}

TEST_P(EveryJoint, EndsWithEitherBody)
{
    for (const bool holderGoes : { false, true })
    {
        PhysicsWorld world(Heavy());
        const Vec3d above(0.0f, 9.0f, 0.0f);
        const PhysicsBodyId post = world.AddBody(Post(above));
        // Breakable, so what watches it must let go of it too.
        const HungCrate hung = HangCrate(world, GetParam(), { .Holder = { post, { above, Quatf::Identity() } },
                                                              .Break = { .Force = 1000.0f } });
        StepTimes(world, 120);
        ASSERT_FALSE(world.IsBodyActive(hung.Crate));
        world.RemoveBody(holderGoes ? post : hung.Crate);
        EXPECT_FALSE(world.IsConstraintValid(hung.Joint));
        EXPECT_EQ(world.ConstraintCount(), 0u);
        StepTimes(world, 30);
        if (holderGoes)
        {
            EXPECT_LT(Height(world, hung.Crate), kLoadHeight - 0.5f);
        }
    }
}

// The backend fills a removed joint's place with its last one.
TEST_P(EveryJoint, AnothersRemovalDoesNotChangeHowTheRestAreSolved)
{
    const auto run = [](bool oneRemoved) {
        PhysicsWorld world(Heavy());
        (void)world.AddBody(Ground());
        std::vector<End> chain;
        for (std::uint32_t link = 0; link < 5; ++link)
        {
            const Vec3d position(1.5f * static_cast<float>(link), 2.0f, 0.0f);
            chain.push_back({ world.AddBody(Crate(position, EntityId{ 10 + link, 1 })), { position, Quatf::Identity() } });
        }
        const HungCrate unrelated = oneRemoved ? HangCrate(world, GetParam(), {}, 30.0f) : HungCrate{};
        for (std::size_t link = 1; link < chain.size(); ++link)
            (void)GetParam().Join(world, { .Holder = chain[link - 1],
                                           .Load = chain[link],
                                           .At = chain[link].Pose.Position + Vec3d::Up() });
        world.RemoveConstraint(unrelated.Joint);
        world.ApplyImpulse(chain[0].Body, Vec3d(0.0f, 3.0f, 2.0f));
        StepTimes(world, 120);
        std::vector<Vec3d> positions;
        for (const End& link : chain)
            positions.push_back(world.GetBodyTransform(link.Body).Position);
        return positions;
    };
    EXPECT_EQ(run(false), run(true));
}

TEST_P(EveryJoint, BreaksAboveItsForceLimitAndNotBelow)
{
    for (const bool loadIsA : { false, true })
        for (const int collisionSteps : { 1, 4 })
        {
            SCOPED_TRACE(testing::Message() << "load is A " << loadIsA << ", collision steps " << collisionSteps);
            PhysicsWorld world(Heavy());
            const HungCrate strong =
                HangCrate(world, GetParam(), { .LoadIsA = loadIsA, .Break = { .Force = 1.25f * kWeight } });
            const HungCrate weak = HangCrate(
                world, GetParam(), { .LoadIsA = loadIsA, .Break = { .Force = 0.8f * kWeight }, .UserData = 77 }, 10.0f);
            world.Step(kDt, collisionSteps);

            ASSERT_EQ(world.BrokenConstraints().size(), 1u);
            EXPECT_EQ(world.BrokenConstraints()[0].Constraint, weak.Joint);
            EXPECT_EQ(world.BrokenConstraints()[0].UserData, 77u);
            EXPECT_FALSE(world.IsConstraintValid(weak.Joint));
            EXPECT_EQ(world.ConstraintCount(), 1u);
            for (int tick = 0; tick < 120; ++tick)
            {
                world.Step(kDt, collisionSteps);
                ASSERT_TRUE(world.BrokenConstraints().empty()) << "reported once, and the strong one holds: " << tick;
            }
            EXPECT_NEAR(Height(world, strong.Crate), kLoadHeight, 0.01f);
            EXPECT_LT(Height(world, weak.Crate), kLoadHeight - 1.0f);
        }
}

// The blow is taken in the first collision step; the last one carries nothing of it.
TEST_P(EveryJoint, ABlowIsReadInWhicheverCollisionStepTakesIt)
{
    const auto breaks = [](float limit) {
        PhysicsWorld world(Weightless());
        const HungCrate hung = HangCrate(world, GetParam(), { .Break = { .Force = limit } });
        world.ApplyImpulse(hung.Crate, Vec3d(0.0f, -1.0f, 0.0f));
        world.Step(kDt, 4);
        return !world.BrokenConstraints().empty();
    };
    const float carried = 1.0f / (kDt / 4.0f);
    EXPECT_TRUE(breaks(0.8f * carried));
    EXPECT_FALSE(breaks(1.25f * carried));
}

TEST_P(EveryJoint, BreaksAboveItsTorqueLimitOnlyIfItHoldsTheTurn)
{
    const auto breaks = [](float limit) {
        PhysicsWorld world(Weightless());
        const HungCrate hung = HangCrate(world, GetParam(), { .Break = { .Torque = limit } });
        world.ApplyAngularImpulse(hung.Crate, Vec3d(0.0f, 1.0f, 0.0f));
        world.Step(kDt);
        return !world.BrokenConstraints().empty();
    };
    const float carried = 1.0f / kDt;
    EXPECT_EQ(breaks(0.8f * carried), GetParam().HoldsTwist);
    EXPECT_FALSE(breaks(1.25f * carried));
    EXPECT_EQ(breaks(0.0f), GetParam().HoldsTwist);
}

// What a joint carried in an earlier, longer step would be over the limit in a short one.
TEST_P(EveryJoint, ASleepingLoadedJointDoesNotBreak)
{
    PhysicsWorld world(Heavy());
    const HungCrate hung = HangCrate(world, GetParam(), { .Break = { .Force = 1.25f * kWeight } });
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(hung.Crate));

    // Something else awake, so the step is a full one, which ends up waking the crate.
    BodyDesc pebble = Solid(kOther, BodyMotion::Dynamic, CollisionShape::MakeSphere(0.05f),
                            Vec3d(0.1f, kLoadHeight + 0.6f, 0.1f));
    pebble.Mass = 1e-4f;
    (void)world.AddBody(pebble);
    int wokeAt = -1;
    for (int tick = 0; tick < 200; ++tick)
    {
        world.Step(kDt / 4.0f);
        if (wokeAt < 0 && world.IsBodyActive(hung.Crate))
            wokeAt = tick;
        ASSERT_TRUE(world.IsConstraintValid(hung.Joint)) << tick << ", woken at " << wokeAt;
    }
    EXPECT_GT(wokeAt, 0) << "the pebble must wake it during a step";
}

TEST_P(EveryJoint, AStepOfNoLengthBreaksNothingAndEndsTheReport)
{
    PhysicsWorld world(Heavy());
    const HungCrate hung = HangCrate(world, GetParam(), { .Break = { .Force = 0.5f * kWeight } });
    world.Step(0.0f);
    EXPECT_TRUE(world.BrokenConstraints().empty());
    EXPECT_TRUE(world.IsConstraintValid(hung.Joint));
    world.Step(kDt);
    EXPECT_EQ(world.BrokenConstraints().size(), 1u);
    world.Step(0.0f);
    EXPECT_TRUE(world.BrokenConstraints().empty());
}

// One check for every kind, so one kind stands for all.
TEST(JointEnds, AreRefusedWhenNoJointCanHoldThem)
{
    PhysicsWorld world(Weightless());
    const End floor{ world.AddBody(Post({})) };
    const End lift{ world.AddBody(Post({}, BodyMotion::Kinematic)) };
    const End crate{ world.AddBody(Crate({})) };
    const End gone{ world.AddBody(Crate({})) };
    world.RemoveBody(gone.Body);
    const Hang refused[] = {
        { .Holder = floor, .Load = lift },
        { .Holder = crate, .Load = crate },
        { .Holder = crate, .Load = gone },
        { .Holder = End{}, .Load = gone },
        { .Holder = End{}, .Load = lift },
        { .Holder = End{}, .Load = End{} },
        { .Load = crate, .Break = { .Force = -1.0f } },
        { .Load = crate, .Break = { .Torque = std::numeric_limits<float>::quiet_NaN() } },
    };
    for (const Hang& hang : refused)
    {
        SCOPED_TRACE(&hang - refused);
#ifdef NDEBUG
        EXPECT_FALSE(kJointKinds[1].Join(world, hang).IsValid());
#else
        EXPECT_DEATH((void)kJointKinds[1].Join(world, hang), "A joint needs");
#endif
    }
    // What a failed AddBody returns, which must not tie the crate to the world.
#ifdef NDEBUG
    EXPECT_FALSE(world.AddBallConstraint({ .A = PhysicsBodyId{}, .B = crate.Body }).IsValid());
#else
    EXPECT_DEATH((void)world.AddBallConstraint({ .A = PhysicsBodyId{}, .B = crate.Body }), "A joint needs");
#endif
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

TEST(JointBreaking, IsReportedInTheOrderTheJointsWereMade)
{
    PhysicsWorld world(Heavy());
    const JointBreakLimits weak{ .Force = 0.5f * kWeight };
    std::vector<PhysicsConstraintId> made;
    const HungCrate first = HangCrate(world, kJointKinds[0], { .Break = weak });
    for (std::size_t kind = 1; kind < kJointKinds.size(); ++kind)
        made.push_back(HangCrate(world, kJointKinds[kind], { .Break = weak }, 10.0f * static_cast<float>(kind)).Joint);
    world.RemoveConstraint(first.Joint);
    made.push_back(HangCrate(world, kJointKinds[0], { .Break = weak }, -10.0f).Joint);
    ASSERT_EQ(made.back().Index, first.Joint.Index) << "the last one made has the first place";

    world.Step(kDt);
    std::vector<PhysicsConstraintId> broken;
    for (const BrokenConstraint& joint : world.BrokenConstraints())
        broken.push_back(joint.Constraint);
    EXPECT_EQ(broken, made);
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

TEST(JointBreaking, WhatHungFromABrokenJointFallsWithTheRestOfItsChain)
{
    PhysicsWorld world(Heavy());
    const JointKind& ball = kJointKinds[1];
    const HungCrate upper = HangCrate(world, ball, { .Break = { .Force = 1.5f * kWeight } });
    const Vec3d below(0.0f, kLoadHeight - 2.0f, 0.0f);
    const PhysicsBodyId lower = world.AddBody(Crate(below, kOther));
    const PhysicsConstraintId between =
        ball.Join(world, { .Holder = { upper.Crate, { Vec3d(0.0f, kLoadHeight, 0.0f), Quatf::Identity() } },
                           .Load = { lower, { below, Quatf::Identity() } },
                           .At = below + Vec3d::Up(),
                           .Break = { .Force = 1.5f * kWeight } });
    StepTimes(world, 30);
    EXPECT_FALSE(world.IsConstraintValid(upper.Joint)) << "it carried both";
    EXPECT_TRUE(world.IsConstraintValid(between)) << "it carried one";
    EXPECT_NEAR(Height(world, upper.Crate) - Height(world, lower), 2.0f, 0.01f);
    EXPECT_LT(Height(world, upper.Crate), kLoadHeight - 0.5f);
}

TEST(JointEnds, CanJoinSaysWhatAddingWouldRefuse)
{
    PhysicsWorld world(Weightless());
    const End floor{ world.AddBody(Post({})) };
    const End lift{ world.AddBody(Post({}, BodyMotion::Kinematic)) };
    const End crate{ world.AddBody(Crate({})) };
    const End other{ world.AddBody(Crate({})) };
    const End gone{ world.AddBody(Crate({})) };
    world.RemoveBody(gone.Body);
    const JointEnd sky = JointEnd::World();

    EXPECT_TRUE(world.CanJoin(crate.Joined(), other.Joined()));
    EXPECT_TRUE(world.CanJoin(crate.Joined(), floor.Joined())) << "a dynamic end and a static one";
    EXPECT_TRUE(world.CanJoin(lift.Joined(), crate.Joined())) << "in either place";
    EXPECT_TRUE(world.CanJoin(sky, crate.Joined()));
    EXPECT_TRUE(world.CanJoin(crate.Joined(), sky));

    EXPECT_FALSE(world.CanJoin(floor.Joined(), lift.Joined())) << "neither end can move";
    EXPECT_FALSE(world.CanJoin(crate.Joined(), crate.Joined())) << "the same end twice";
    EXPECT_FALSE(world.CanJoin(crate.Joined(), gone.Joined())) << "a body that is gone";
    EXPECT_FALSE(world.CanJoin(sky, gone.Joined()));
    EXPECT_FALSE(world.CanJoin(sky, lift.Joined()));
    EXPECT_FALSE(world.CanJoin(sky, sky));
    EXPECT_FALSE(world.CanJoin(JointEnd(PhysicsBodyId{}), crate.Joined())) << "what a failed AddBody returns";
    EXPECT_EQ(world.ConstraintCount(), 0u);
}

namespace
{
std::vector<PhysicsConstraintId> BrokenIds(const PhysicsWorld& world)
{
    std::vector<PhysicsConstraintId> broken;
    for (const BrokenConstraint& joint : world.BrokenConstraints())
        broken.push_back(joint.Constraint);
    return broken;
}
} // namespace

TEST(JointOrdering, ListedJointsAreSolvedInTheOrderListedAndTheRestKeepTheirPlaces)
{
    PhysicsWorld world(Heavy());
    const JointBreakLimits weak{ .Force = 0.5f * kWeight };
    std::vector<PhysicsConstraintId> made;
    for (int link = 0; link < 4; ++link)
        made.push_back(HangCrate(world, kJointKinds[1], { .Break = weak }, 10.0f * static_cast<float>(link)).Joint);
    const HungCrate removed = HangCrate(world, kJointKinds[1], { .Break = weak }, 50.0f);
    world.RemoveConstraint(removed.Joint);

    // The last, the second and the first, with what is not a live joint among them.
    const PhysicsConstraintId order[] = { made[3], removed.Joint, PhysicsConstraintId{}, made[1], made[0] };
    world.OrderConstraints(order);
    world.Step(kDt);
    EXPECT_EQ(BrokenIds(world), (std::vector{ made[3], made[1], made[2], made[0] }))
        << "the third was not listed and keeps the third place";
}

TEST(JointOrdering, AJointListedTwiceTakesTheFirstPlace)
{
    PhysicsWorld world(Heavy());
    const JointBreakLimits weak{ .Force = 0.5f * kWeight };
    const PhysicsConstraintId first = HangCrate(world, kJointKinds[1], { .Break = weak }).Joint;
    const PhysicsConstraintId second = HangCrate(world, kJointKinds[1], { .Break = weak }, 10.0f).Joint;
    const PhysicsConstraintId order[] = { second, first, second };
    world.OrderConstraints(order);
    world.Step(kDt);
    EXPECT_EQ(BrokenIds(world), (std::vector{ second, first }));
}

TEST(JointOrdering, WakesNothing)
{
    PhysicsWorld world(Heavy());
    const HungCrate a = HangCrate(world, kJointKinds[1]);
    const HungCrate b = HangCrate(world, kJointKinds[1], {}, 10.0f);
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(a.Crate));
    ASSERT_FALSE(world.IsBodyActive(b.Crate));

    const PhysicsConstraintId order[] = { b.Joint, a.Joint };
    world.OrderConstraints(order);
    EXPECT_FALSE(world.IsBodyActive(a.Crate));
    EXPECT_FALSE(world.IsBodyActive(b.Crate));
    world.OrderConstraints({});
    EXPECT_FALSE(world.IsBodyActive(a.Crate));
}
