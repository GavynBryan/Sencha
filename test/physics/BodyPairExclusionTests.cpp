// Pairs of bodies told to pass through each other: alive at once whether the pair is
// falling, at rest or asleep, and gone with either body.

#include "ContactScene.h"

#include <gtest/gtest.h>

#include <physics/PhysicsQueries.h>
#include <physics/SensorOverlaps.h>

namespace
{
using namespace ContactScene;

constexpr EntityId kUpper{ 3, 1 };

// One crate resting on another on the ground.
struct Stack
{
    PhysicsWorld World;
    PhysicsBodyId Floor = World.AddBody(Ground());
    PhysicsBodyId Lower = World.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    PhysicsBodyId Upper = World.AddBody(Crate(Vec3d(0.0f, 1.5f, 0.0f), kUpper));

    void Settle(bool asleep)
    {
        StepTimes(World, asleep ? 120 : 10);
        ASSERT_EQ(World.IsBodyActive(Lower), !asleep);
        ASSERT_EQ(World.IsBodyActive(Upper), !asleep);
        ASSERT_NEAR(Height(World, Upper), 1.5f, 0.03f);
    }
};

class ExclusionAtRest : public testing::TestWithParam<bool>
{
};
INSTANTIATE_TEST_SUITE_P(AwakeAndAsleep, ExclusionAtRest, testing::Bool(),
                         [](const auto& asleep) { return asleep.param ? "Asleep" : "Awake"; });
} // namespace

TEST(BodyPairExclusion, APairPassesThroughWithNoEventAndNoQuestion)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 2.0f, 0.0f)));
    int asked = 0;
    world.SetContactPredicate([&asked](const BodyContact&) { ++asked; return true; });

    world.ExcludePair(crate, floor);
    EXPECT_TRUE(world.IsPairExcluded(crate, floor));
    EXPECT_TRUE(world.IsPairExcluded(floor, crate));

    EXPECT_TRUE(StepEvents(world, 60).empty());
    EXPECT_EQ(asked, 0);
    EXPECT_LT(Height(world, crate), -1.0f);
}

TEST(BodyPairExclusion, OnlyTheNamedPairPassesThrough)
{
    Stack stack;
    stack.World.ExcludePair(stack.Lower, stack.Upper);
    StepTimes(stack.World, 120);

    EXPECT_NEAR(Height(stack.World, stack.Lower), 0.5f, 0.03f);
    EXPECT_NEAR(Height(stack.World, stack.Upper), 0.5f, 0.03f);
}

TEST(BodyPairExclusion, ASweptBodyPassesThrough)
{
    const auto reached = [](bool excluded) {
        PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Zero() });
        const PhysicsBodyId wall = world.AddBody(
            Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.05f, 5.0f, 5.0f)), Vec3d::Zero()));
        BodyDesc desc = Solid(kMover, BodyMotion::Dynamic, CollisionShape::MakeSphere(0.1f), Vec3d(-1.0f, 0.0f, 0.0f));
        desc.MotionQuality = BodyMotionQuality::Swept;
        const PhysicsBodyId ball = world.AddBody(desc);
        world.SetLinearVelocity(ball, Vec3d(200.0f, 0.0f, 0.0f));
        if (excluded)
            world.ExcludePair(wall, ball);
        world.Step(kDt);
        return world.GetBodyTransform(ball).Position.X;
    };

    EXPECT_LT(reached(false), 0.0f);
    EXPECT_GT(reached(true), 2.0f);
}

TEST_P(ExclusionAtRest, ExcludingAPairLetsItFallThroughInTheNextStep)
{
    Stack stack;
    stack.Settle(GetParam());

    stack.World.ExcludePair(stack.Upper, stack.Lower);
    const std::vector<ContactEvent> first = StepEvents(stack.World, 1);
    EXPECT_LT(stack.World.GetLinearVelocity(stack.Upper).Y, -0.9f * 9.81f * kDt);
    EXPECT_EQ(Count(first, ContactTransition::Ended), 1) << "what was touching has parted";

    StepTimes(stack.World, 120);
    EXPECT_NEAR(Height(stack.World, stack.Upper), 0.5f, 0.03f);
    EXPECT_NEAR(Height(stack.World, stack.Lower), 0.5f, 0.03f);
}

TEST_P(ExclusionAtRest, ExcludingABodyFromWhatIsStaticDropsIt)
{
    Stack stack;
    stack.Settle(GetParam());

    stack.World.ExcludePair(stack.Floor, stack.Lower);
    stack.World.Step(kDt);
    EXPECT_LT(stack.World.GetLinearVelocity(stack.Lower).Y, -0.9f * 9.81f * kDt);
}

TEST_P(ExclusionAtRest, IncludingAnOverlappingPairPushesItApart)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(Ground());
    const PhysicsBodyId left = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    const PhysicsBodyId right = world.AddBody(Crate(Vec3d(0.6f, 0.5f, 0.0f), kUpper));
    ASSERT_TRUE(floor.IsValid());
    world.ExcludePair(left, right);
    const auto apart = [&] {
        return world.GetBodyTransform(right).Position.X - world.GetBodyTransform(left).Position.X;
    };
    StepTimes(world, GetParam() ? 120 : 10);
    ASSERT_EQ(world.IsBodyActive(left), !GetParam());
    ASSERT_NEAR(apart(), 0.6f, 1e-3f);

    world.IncludePair(right, left);
    EXPECT_FALSE(world.IsPairExcluded(left, right));
    const std::vector<ContactEvent> first = StepEvents(world, 1);
    EXPECT_EQ(Count(first, ContactTransition::Began), 1);
    EXPECT_GT(apart(), 0.61f);
    StepTimes(world, 60);
    EXPECT_GT(apart(), 0.97f);
}

TEST(BodyPairExclusion, AskingForWhatAlreadyHoldsWakesNothing)
{
    Stack stack;
    stack.Settle(true);
    stack.World.IncludePair(stack.Lower, stack.Upper);
    EXPECT_FALSE(stack.World.IsBodyActive(stack.Lower));

    stack.World.ExcludePair(stack.Lower, stack.Upper);
    StepTimes(stack.World, 180);
    ASSERT_FALSE(stack.World.IsBodyActive(stack.Upper));
    stack.World.ExcludePair(stack.Upper, stack.Lower);
    EXPECT_FALSE(stack.World.IsBodyActive(stack.Upper));
}

TEST(BodyPairExclusion, WhatIsNoPairOfBodiesIsIgnored)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(Ground());
    const PhysicsBodyId gone = world.AddBody(Crate(Vec3d(0.0f, 5.0f, 0.0f)));
    world.RemoveBody(gone);

    world.ExcludePair(floor, floor);
    world.ExcludePair(floor, gone);
    world.ExcludePair(PhysicsBodyId{}, floor);
    world.IncludePair(floor, gone);
    EXPECT_FALSE(world.IsPairExcluded(floor, floor));
    EXPECT_FALSE(world.IsPairExcluded(floor, gone));
    EXPECT_FALSE(world.IsPairExcluded(PhysicsBodyId{}, floor));
}

// The backend's body ids repeat after a few hundred bodies at one index, so a pair kept
// past its body's removal would come back to life.
TEST(BodyPairExclusion, ALaterBodyWithTheSameIdInheritsNoPair)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(Ground());
    const PhysicsBodyId first = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    world.ExcludePair(floor, first);
    world.RemoveBody(first);

    PhysicsBodyId later = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    for (int made = 0; made < 1000 && later != first; ++made)
    {
        world.RemoveBody(later);
        later = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    }
    ASSERT_EQ(later, first);
    EXPECT_FALSE(world.IsPairExcluded(floor, later));
    StepTimes(world, 30);
    EXPECT_NEAR(Height(world, later), 0.5f, 0.03f);
}

TEST(BodyPairExclusion, RemovingABodyLeavesItsPartnersOtherPairs)
{
    Stack stack;
    stack.World.ExcludePair(stack.Upper, stack.Lower);
    stack.World.ExcludePair(stack.Upper, stack.Floor);
    stack.World.RemoveBody(stack.Lower);
    EXPECT_TRUE(stack.World.IsPairExcluded(stack.Upper, stack.Floor));
    StepTimes(stack.World, 60);
    EXPECT_LT(Height(stack.World, stack.Upper), 0.0f);
}

// An exclusion is about what the step solves. A sensor and a query only look.
TEST(BodyPairExclusion, SensorsAndQueriesStillFindAnExcludedBody)
{
    PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Zero() });
    BodyDesc sensorDesc;
    sensorDesc.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    sensorDesc.IsTrigger = true;
    sensorDesc.Layer = CollisionLayer::Trigger;
    sensorDesc.UserData = PackEntity(kUpper);
    const PhysicsBodyId sensor = world.AddBody(sensorDesc);
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d::Zero()));
    world.ExcludePair(sensor, crate);
    world.Step(kDt);

    SensorOverlaps overlaps;
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ kUpper, kMover }));

    const RaycastHit hit = PhysicsQueries(world).Raycast(Vec3d(0.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 10.0f,
                                                         PhysicsQueryFilter{ .IncludeTriggers = false });
    EXPECT_EQ(hit.Entity, kMover);
}

// A game and a joint may each hold one pair apart, and each lets go of only its own hold.
TEST(BodyPairExclusion, AGameAndAJointEachUndoOnlyTheirOwn)
{
    Stack stack;
    const auto fallsThrough = [&] {
        StepTimes(stack.World, 120);
        return Height(stack.World, stack.Upper) < 1.0f;
    };

    stack.World.ExcludePair(stack.Upper, stack.Lower);
    stack.World.ExcludePair(stack.Lower, stack.Upper, PairExclusion::Joined);
    stack.World.IncludePair(stack.Upper, stack.Lower, PairExclusion::Joined);
    EXPECT_TRUE(stack.World.IsPairExcluded(stack.Upper, stack.Lower)) << "the game's own stays";
    stack.World.IncludePair(stack.Upper, stack.Lower);
    EXPECT_FALSE(stack.World.IsPairExcluded(stack.Upper, stack.Lower));

    stack.World.ExcludePair(stack.Upper, stack.Lower, PairExclusion::Joined);
    stack.World.IncludePair(stack.Upper, stack.Lower);
    EXPECT_TRUE(stack.World.IsPairExcluded(stack.Lower, stack.Upper)) << "asking again does not undo a joint's";
    EXPECT_TRUE(fallsThrough());
    stack.World.IncludePair(stack.Lower, stack.Upper, PairExclusion::Joined);
    EXPECT_FALSE(stack.World.IsPairExcluded(stack.Upper, stack.Lower));
}

TEST(BodyPairExclusion, AGameThatExcludedFirstKeepsThePairWhenAJointReleasesIt)
{
    Stack stack;
    stack.Settle(false);
    stack.World.ExcludePair(stack.Upper, stack.Lower);
    stack.World.ExcludePair(stack.Upper, stack.Lower, PairExclusion::Joined);
    stack.World.IncludePair(stack.Upper, stack.Lower, PairExclusion::Joined);
    StepTimes(stack.World, 120);
    EXPECT_TRUE(stack.World.IsPairExcluded(stack.Upper, stack.Lower));
    EXPECT_NEAR(Height(stack.World, stack.Upper), 0.5f, 0.03f) << "it fell through, as the game asked";
}
