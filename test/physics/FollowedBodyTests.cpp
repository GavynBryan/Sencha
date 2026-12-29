// Dynamic bodies on a client, where they go where the machine that simulates them says (docs/physics/rigid-bodies.md,
// "Bodies on a client").

#include "../support/TurnedUps.h"
#include "ClientScene.h"


#include <gtest/gtest.h>

namespace
{
constexpr float kDt = ClientScene::kDt;
constexpr float kHalf = 0.4f;
const Vec3d kInTheAir(3.0f, 4.0f, 0.0f);
} // namespace

TEST(FollowedBody, StaysWhereItIsToldAndNothingHereMovesIt)
{
    ClientScene scene;
    const EntityId crate = scene.Box(kInTheAir, 20.0f, kHalf);
    scene.Tick(30);
    EXPECT_TRUE(scene.Simulation().IsFollowed(scene.BodyOf(crate)));
    EXPECT_EQ(scene.PoseOf(crate).Position, kInTheAir) << "it does not fall";

    scene.Simulation().ApplyImpulse(scene.BodyOf(crate), Vec3d(500.0f, 0.0f, 0.0f));
    scene.Tick();
    EXPECT_EQ(scene.PoseOf(crate).Position, kInTheAir) << "nor does a push reach it";

    const Vec3d next = kInTheAir + Vec3d(0.05f, 0.0f, 0.0f);
    scene.Told(crate, next);
    scene.Tick();
    EXPECT_LT((scene.PoseOf(crate).Position - next).Magnitude(), 1.0e-5f);
    EXPECT_EQ(scene.Reader().TryGet<LocalTransform>(crate)->Value.Position, next) << "what was told is not written over";
    EXPECT_NEAR(scene.VelocityOf(crate).X, 0.05f / kDt, 1.0e-3f) << "whoever stands on it feels it go";
}

TEST(FollowedBody, OnePlacedSomewhereElseDidNotTravelThere)
{
    ClientScene scene;
    const EntityId crate = scene.Box(kInTheAir, 20.0f, kHalf);
    scene.Tick(2);
    scene.Told(crate, kInTheAir + Vec3d(10.0f, 0.0f, 0.0f));
    RequestTransformHistorySnap(scene.Entities(), crate);
    scene.Tick();
    EXPECT_EQ(scene.PoseOf(crate).Position, kInTheAir + Vec3d(10.0f, 0.0f, 0.0f));
    EXPECT_EQ(scene.VelocityOf(crate), Vec3d::Zero());
}

// The session ends, and the level goes on here.
TEST(FollowedBody, GoesOnAsItWasGoingWhenThisMachineTakesOver)
{
    ClientScene scene;
    const EntityId crate = scene.Box(kInTheAir, 20.0f, kHalf);
    const EntityId resting = scene.Box(Vec3d(-3.0f, kHalf, 0.0f), 20.0f, kHalf);
    scene.Entities().TryGet<RigidBody>(resting)->LinearVelocity = Vec3d(9.0f, 0.0f, 0.0f);
    scene.Tick(2);
    Vec3d at = kInTheAir;
    for (int tick = 0; tick < 10; ++tick)
    {
        at += Vec3d(0.05f, 0.0f, 0.0f);
        scene.Told(crate, at);
        scene.Tick();
    }

    scene.FollowAnother(false);
    scene.Tick();
    EXPECT_FALSE(scene.Simulation().IsFollowed(scene.BodyOf(crate)));
    EXPECT_NEAR(scene.VelocityOf(crate).X, 3.0f, 0.01f);
    EXPECT_NEAR(scene.VelocityOf(crate).Y, -9.81f * kDt, 0.01f) << "it falls from here on";
    EXPECT_LT(scene.VelocityOf(resting).Magnitude(), 0.2f) << "not at the speed the level started it with";

    scene.FollowAnother(true);
    const Vec3d now = scene.PoseOf(crate).Position;
    scene.Tick(5);
    EXPECT_LT((scene.PoseOf(crate).Position - now).Magnitude(), 1.0e-5f) << "and is followed again";
}

TEST(FollowedBody, OneWithAnUpOfItsOwnIsMovedByNothingHereUntilThisMachineTakesOver)
{
    ClientScene scene;
    const EntityId crate = scene.Box(kInTheAir, 20.0f, kHalf);
    scene.Entities().AddComponent<GravityFrame>(crate, GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)));
    scene.Tick(30);
    EXPECT_EQ(scene.PoseOf(crate).Position, kInTheAir);
    EXPECT_EQ(scene.Simulation().OwnUpCount(), 0u);

    scene.FollowAnother(false);
    scene.Tick();
    EXPECT_NEAR(scene.VelocityOf(crate).X, 9.81f * kDt, 0.01f) << "it falls its own way from here on";
    EXPECT_NEAR(scene.VelocityOf(crate).Y, 0.0f, 0.01f);
}

TEST(FollowedBody, IsFollowedStillWhenItsColliderChanges)
{
    ClientScene scene;
    const EntityId crate = scene.Box(kInTheAir, 20.0f, kHalf);
    scene.Tick(2);

    scene.Entities().TryGet<Collider>(crate)->Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    scene.Tick(5);
    EXPECT_TRUE(scene.Simulation().IsFollowed(scene.BodyOf(crate)));
    EXPECT_NEAR(scene.Simulation().GetWorldBounds(scene.BodyOf(crate)).HalfExtent().X, 1.0f, 0.05f);
    EXPECT_EQ(scene.PoseOf(crate).Position, kInTheAir) << "and nothing here moves it";
}

TEST(FollowedBody, ACharacterStandsOnItAndRidesIt)
{
    ClientScene scene;
    const EntityId raft = scene.Box(Vec3d(0.0f, kHalf, 0.0f), 200.0f, kHalf);
    const EntityId player = scene.Predicted(Vec3d(0.0f, 2.0f * kHalf + 0.01f, 0.0f));
    scene.Tick(20);
    ASSERT_EQ(scene.Reader().TryGet<SupportState>(player)->Surface, raft);
    const Vec3d from = scene.Feet(player);
    Vec3d at(0.0f, kHalf, 0.0f);
    for (int tick = 0; tick < 60; ++tick)
    {
        at += Vec3d(0.03f, 0.0f, 0.0f);
        scene.Told(raft, at);
        scene.Tick();
    }
    EXPECT_NEAR(scene.Feet(player).X - from.X, at.X, 0.1f);
    EXPECT_NEAR(scene.Feet(player).Y, from.Y, 0.02f);
}

// The other machine settles the blow by mass and says where it left the character. A platform would shove it along.
TEST(FollowedBody, OneThatComesAtACharacterDoesNotCarryItOff)
{
    ClientScene scene;
    const EntityId player = scene.Predicted(Vec3d::Zero());
    const float touching = 0.3f + kHalf;
    Vec3d at(-2.0f, 1.0f, 0.0f);
    const EntityId crate = scene.Box(at, 5.0f, kHalf);
    scene.Tick(10);
    const Vec3d from = scene.Feet(player);
    // At 10 m/s, and stopped where it meets the character, as the other machine has it.
    while (at.X < -touching)
    {
        at.X = std::min(at.X + 10.0f * kDt, -touching);
        scene.Told(crate, at);
        scene.Tick();
    }
    scene.Tick(30);
    EXPECT_LT((scene.Feet(player) - from).Magnitude(), 0.05f);
}

TEST(FollowedBody, HoldsUpACharacterThatWalksIntoIt)
{
    ClientScene scene;
    const EntityId player = scene.Predicted(Vec3d::Zero());
    (void)scene.Box(Vec3d(2.0f, 1.0f, 0.0f), 5.0f, 1.0f);
    scene.Tick(10);
    scene.Walk(player, Vec3d(4.0f, 0.0f, 0.0f));
    scene.Tick(60);
    EXPECT_NEAR(scene.Feet(player).X, 1.0f - 0.3f, 0.05f);
}

// The door hangs on the other machine's hinge, and nobody is told that this one lacks it.
TEST(FollowedBody, NoJointIsMadeToItAndNoneIsMissed)
{
    ClientScene scene;
    const HungDoor hung(scene);
    scene.Tick(5);
    EXPECT_FALSE(scene.IsMade(hung.Joint));
    EXPECT_EQ(scene.Joints().FaultOf(hung.Joint), JointFault::None);
    EXPECT_TRUE(scene.Lines.Errors().empty());

    scene.FollowAnother(false);
    scene.Tick(2);
    EXPECT_TRUE(scene.IsMade(hung.Joint));
}

TEST(FollowedBody, WhoCarriesOneWalksThroughItAndMeetsItAgainOnceTheyAreApart)
{
    ClientScene scene;
    const EntityId player = scene.Predicted(Vec3d::Zero());
    const Vec3d held(1.0f, 1.0f, 0.0f);
    const EntityId crate = scene.Box(held, 10.0f, kHalf);
    scene.Tick(2);
    // As it arrives: what is carried, and not how.
    scene.Entities().AddComponent(player, BodyCarry{ .Body = { .Entity = crate, .Target = {} } });
    scene.Tick();
    EXPECT_TRUE(scene.Verbs.Carrying(player)) << "a client can ask";
    EXPECT_EQ(scene.Carry.HeldCount(), 0u) << "but holds nothing";

    // It lags behind the one who carries it, who would otherwise run into it.
    scene.Walk(player, Vec3d(4.0f, 0.0f, 0.0f));
    scene.Tick(15);
    EXPECT_NEAR(scene.Feet(player).X, 1.0f, 0.05f) << "in the middle of it";

    scene.Entities().TryGet<BodyCarry>(player)->Body = {};
    scene.Tick(30);
    EXPECT_NEAR(scene.Feet(player).X, 3.0f, 0.05f) << "let go, and still out of its way until they are apart";

    scene.Walk(player, Vec3d(-4.0f, 0.0f, 0.0f));
    scene.Tick(60);
    EXPECT_NEAR(scene.Feet(player).X, held.X + kHalf + 0.3f, 0.05f);
}
