// A body falls along its own up (docs/physics/rigid-bodies.md, "A body's own gravity").

#include "../support/TurnedUps.h"
#include "BodyTrace.h"
#include "ContactScene.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <vector>

using namespace ContactScene;

namespace
{
constexpr float kG = 9.81f;
constexpr int kTicksToRest = 240;

BodyDesc Falling(BodyDesc desc, const Vec3d& up, float scale = 1.0f)
{
    desc.Up = up;
    desc.GravityScale = scale;
    return desc;
}

Vec3d UpAfter(const Quatf& turn) { return UpOf(GravityFrameTurnedBy(turn)); }

struct Fall
{
    const char* Name;
    Vec3d Up;
    float Scale;
    Vec3d World = Vec3d::Down() * kG;
    // Downwards for the World's strength, so against `Up` where the scale is above zero.
    float Strength = kG;
};

const Fall kFalls[] = {
    { "as the World does", Vec3d::Up(), 1.0f },
    { "to a wall", Vec3d(1.0f, 0.0f, 0.0f), 1.0f },
    { "to the ceiling", Vec3d(0.0f, -1.0f, 0.0f), 1.0f },
    { "along no axis", UpAfter(TurnedByDegrees(37.0f, 71.0f, -112.0f)), 1.0f },
    { "not at all", Vec3d(1.0f, 0.0f, 0.0f), 0.0f },
    { "off the wall", Vec3d(1.0f, 0.0f, 0.0f), -1.0f },
    { "twice as hard", Vec3d(0.0f, 0.0f, 1.0f), 2.0f },
    { "in a weaker World", Vec3d(1.0f, 0.0f, 0.0f), 1.0f, Vec3d::Down() * 3.0f, 3.0f },
    { "in a World that pulls up", Vec3d(1.0f, 0.0f, 0.0f), 1.0f, Vec3d::Up() * kG, -kG },
    { "in a World without gravity", Vec3d(1.0f, 0.0f, 0.0f), 1.0f, Vec3d::Zero(), 0.0f },
};

// A ball dropped on a floor in a world that is turned whole, the way it falls included.
struct TurnedRoom
{
    TurnedRoom(const Quatf& turn, BodyDesc dropped)
        : Turn(turn)
    {
        (void)World.AddBody(Turned(Ground()));
        Dropped = World.AddBody(Falling(Turned(dropped), UpAfter(turn)));
    }

    [[nodiscard]] BodyDesc Turned(const BodyDesc& desc) const
    {
        return At(desc, Compose({ Vec3d::Zero(), Turn }, { desc.Position, desc.Rotation }));
    }
    [[nodiscard]] Vec3d Inside(const Vec3d& vector) const { return Turn.Conjugate().RotateVector(vector); }
    [[nodiscard]] Vec3d Place() const { return Inside(World.GetBodyTransform(Dropped).Position); }

    Quatf Turn;
    PhysicsWorld World;
    PhysicsBodyId Dropped;
};
} // namespace

TEST(BodyGravity, ItFallsAgainstItsUpByItsScaleOfTheWorldsStrengthHoweverTheStepIsSplit)
{
    for (const Fall& fall : kFalls)
        for (const int collisionSteps : { 1, 3 })
        {
            SCOPED_TRACE(std::format("{} in {}", fall.Name, collisionSteps));
            PhysicsWorld world(PhysicsWorldConfig{ .Gravity = fall.World });
            const PhysicsBodyId body = world.AddBody(Falling(Crate(Vec3d::Zero()), fall.Up, fall.Scale));
            const Vec3d expected = -fall.Up * (fall.Scale * fall.Strength);
            EXPECT_LT((world.GetFallAcceleration(body) - expected).Magnitude(), 1.0e-5f);
            constexpr int kTicks = 30;
            for (int tick = 0; tick < kTicks; ++tick)
                world.Step(kDt, collisionSteps);
            EXPECT_LT((world.GetLinearVelocity(body) - expected * (kTicks * kDt)).Magnitude(), 1.0e-3f);
            EXPECT_EQ(world.GetGravityScale(body), fall.Scale) << "as it was given";
            EXPECT_EQ(world.GetUp(body), fall.Up);
        }
}

TEST(BodyGravity, TheUpAndTheScaleChangeTogetherOnALiveBody)
{
    PhysicsWorld world;
    const PhysicsBodyId body = world.AddBody(Crate(Vec3d::Zero()));
    const auto velocityAfterASecond = [&] {
        world.SetLinearVelocity(body, Vec3d::Zero());
        StepTimes(world, 60);
        return world.GetLinearVelocity(body);
    };
    world.SetBodyGravity(body, 0.5f, Vec3d(0.0f, 0.0f, 1.0f));
    EXPECT_LT((velocityAfterASecond() - Vec3d(0.0f, 0.0f, -0.5f * kG)).Magnitude(), 2.0e-3f);
    world.SetBodyGravity(body, 2.0f, Vec3d(1.0f, 0.0f, 0.0f));
    EXPECT_LT((velocityAfterASecond() - Vec3d(-2.0f * kG, 0.0f, 0.0f)).Magnitude(), 5.0e-3f);
    world.SetGravity(Vec3d::Down());
    EXPECT_LT((velocityAfterASecond() - Vec3d(-2.0f, 0.0f, 0.0f)).Magnitude(), 1.0e-3f) << "in a weaker World";
    world.SetBodyGravity(body, 2.0f, Vec3d::Up());
    EXPECT_LT((velocityAfterASecond() - Vec3d(0.0f, -2.0f, 0.0f)).Magnitude(), 1.0e-3f) << "and the World's way again";
}

TEST(BodyGravity, ItComesToRestOnAWallAndSleepsAsOnAFloor)
{
    TurnedRoom upright(Quatf::Identity(), Crate(Vec3d(0.0f, 1.5f, 0.0f)));
    StepTimes(upright.World, kTicksToRest);
    ASSERT_FALSE(upright.World.IsBodyActive(upright.Dropped));
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        TurnedRoom room(turn.Rotation, Crate(Vec3d(0.0f, 1.5f, 0.0f)));
        StepTimes(room.World, kTicksToRest);
        EXPECT_FALSE(room.World.IsBodyActive(room.Dropped));
        EXPECT_LT((room.Place() - upright.Place()).Magnitude(), 5.0e-3f);
    }
}

TEST(BodyGravity, AStepOfNoTimeAddsNothing)
{
    PhysicsWorld world;
    const PhysicsBodyId body = world.AddBody(Falling(Crate(Vec3d::Zero()), Vec3d(1.0f, 0.0f, 0.0f)));
    for (int step = 0; step < 10; ++step)
        world.Step(0.0f);
    world.Step(kDt);
    EXPECT_NEAR(world.GetLinearVelocity(body).X, -kG * kDt, 1.0e-4f);
}

// Each leans on the other by its own weight: one stands on the floor, and one falls sideways against it.
TEST(BodyGravity, TwoThatFallDifferentWaysRestAgainstEachOther)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc stands = Crate(Vec3d(0.0f, 0.5f, 0.0f));
    stands.Mass = 100.0f;
    BodyDesc leans = Crate(Vec3d(1.5f, 0.6f, 0.0f), EntityId{ 3, 1 });
    leans.Mass = 5.0f;
    const PhysicsBodyId standing = world.AddBody(stands);
    const PhysicsBodyId leaning = world.AddBody(Falling(leans, Vec3d(1.0f, 0.0f, 0.0f)));
    StepTimes(world, kTicksToRest);
    EXPECT_LT((world.GetBodyTransform(standing).Position - stands.Position).Magnitude(), 0.02f);
    EXPECT_LT((world.GetBodyTransform(leaning).Position - Vec3d(1.0f, 0.6f, 0.0f)).Magnitude(), 0.03f);
    EXPECT_FALSE(world.IsBodyActive(standing));
    EXPECT_FALSE(world.IsBodyActive(leaning));
}

TEST(BodyGravity, TheStepHasNothingToDoForThoseThatFallTheWorldsWay)
{
    PhysicsWorld world;
    const PhysicsBodyId worldsWay = world.AddBody(Falling(Crate(Vec3d::Zero()), Vec3d::Up(), 0.5f));
    BodyDesc lift = Falling(Crate(Vec3d(9.0f, 0.0f, 0.0f), EntityId{ 3, 1 }), Vec3d(1.0f, 0.0f, 0.0f));
    lift.Motion = BodyMotion::Kinematic;
    const PhysicsBodyId kinematic = world.AddBody(lift);
    world.SetBodyGravity(kinematic, 1.0f, Vec3d(0.0f, 0.0f, 1.0f));
    StepTimes(world, 5);
    EXPECT_EQ(world.OwnUpCount(), 0u);
    EXPECT_EQ(world.GetFallAcceleration(kinematic), Vec3d::Zero());

    world.SetBodyGravity(worldsWay, 0.5f, Vec3d(1.0f, 0.0f, 0.0f));
    world.SetBodyGravity(worldsWay, 0.7f, Vec3d(0.0f, 0.0f, 1.0f));
    const PhysicsBodyId ownWay =
        world.AddBody(Falling(Crate(Vec3d(-9.0f, 0.0f, 0.0f), EntityId{ 4, 1 }), Vec3d(1.0f, 0.0f, 0.0f)));
    EXPECT_EQ(world.OwnUpCount(), 2u) << "each once";
    world.SetBodyGravity(worldsWay, 0.5f, Vec3d::Up());
    EXPECT_EQ(world.OwnUpCount(), 1u);
    world.RemoveBody(ownWay);
    EXPECT_EQ(world.OwnUpCount(), 0u) << "nothing is left of a body that is gone";
}

TEST(BodyGravity, ItDoesNotMatterInWhichOrderTheyWereGivenTheirUps)
{
    const auto fallen = [](bool backwards) {
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        std::vector<PhysicsBodyId> bodies;
        for (std::uint32_t index = 0; index < 6; ++index)
            bodies.push_back(world.AddBody(
                Crate(Vec3d(0.8f * static_cast<float>(index), 1.0f + static_cast<float>(index % 3), 0.0f),
                      EntityId{ 10 + index, 1 })));
        const std::vector<TurnedUp> turns = TurnsOntoAnything();
        for (std::size_t given = 0; given < bodies.size(); given += 2)
        {
            const std::size_t index = backwards ? bodies.size() - 2 - given : given;
            world.SetBodyGravity(bodies[index], 1.0f, UpAfter(turns[index].Rotation));
        }
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 120; ++tick)
        {
            world.Step(kDt);
            HashBodies(hash, world, bodies);
        }
        return hash;
    };
    EXPECT_EQ(fallen(false), fallen(true));
}

namespace
{
BodyDesc Ball(float height, float bounce)
{
    BodyDesc ball = Crate(Vec3d(0.0f, height, 0.0f));
    ball.Shape = CollisionShape::MakeSphere(0.5f);
    ball.Restitution = bounce;
    return ball;
}
} // namespace

TEST(BodyGravity, ABallBouncesOffAWallAsFastAsOffAFloor)
{
    const auto rebound = [](const Quatf& turn, float bounce, int collisionSteps) {
        TurnedRoom room(turn, Ball(0.5f, bounce));
        room.World.SetLinearVelocity(room.Dropped, turn.RotateVector(Vec3d(0.0f, -6.0f, 0.0f)));
        room.World.Step(kDt, collisionSteps);
        return room.Inside(room.World.GetLinearVelocity(room.Dropped)).Y;
    };
    for (const float bounce : { 0.3f, 1.0f })
        for (const int collisionSteps : { 1, 3 })
        {
            const float offAFloor = rebound(Quatf::Identity(), bounce, collisionSteps);
            ASSERT_GT(offAFloor, 1.0f);
            for (const TurnedUp& turn : TurnsOntoAnything())
                EXPECT_NEAR(rebound(turn.Rotation, bounce, collisionSteps), offAFloor, 2.0e-3f)
                    << turn.Name << ", bounce " << bounce << " in " << collisionSteps;
        }
}

TEST(BodyGravity, ALivelyBallComesToRestOnAWallToo)
{
    constexpr int kTwentySeconds = 1200;
    TurnedRoom floor(Quatf::Identity(), Ball(1.5f, 0.9f));
    StepTimes(floor.World, kTwentySeconds);
    ASSERT_FALSE(floor.World.IsBodyActive(floor.Dropped));
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        TurnedRoom room(turn.Rotation, Ball(1.5f, 0.9f));
        StepTimes(room.World, kTwentySeconds);
        EXPECT_FALSE(room.World.IsBodyActive(room.Dropped));
        EXPECT_NEAR(room.Place().Y, 0.5f, 0.02f);
    }
}

// What both gain in the step is no part of how they meet, and what one gains alone is.
TEST(BodyGravity, TwoBallsInTheAirPartAsFastWhicheverWayTheyFall)
{
    const auto parting = [](const Vec3d& lowerUp, const Vec3d& upperUp) {
        PhysicsWorld world;
        const PhysicsBodyId lower = world.AddBody(Falling(Ball(0.0f, 1.0f), lowerUp));
        const PhysicsBodyId upper = world.AddBody(Falling(Ball(1.0f, 1.0f), upperUp));
        world.SetLinearVelocity(upper, Vec3d(0.0f, -6.0f, 0.0f));
        world.Step(kDt);
        return (world.GetLinearVelocity(upper) - world.GetLinearVelocity(lower)).Y;
    };
    const Vec3d wall(1.0f, 0.0f, 0.0f);
    EXPECT_NEAR(parting(Vec3d::Up(), Vec3d::Up()), 6.0f, 2.0e-2f);
    EXPECT_NEAR(parting(-Vec3d::Up(), -Vec3d::Up()), 6.0f, 2.0e-2f);
    EXPECT_NEAR(parting(Vec3d::Up(), wall), 6.0f, 2.0e-2f);
    EXPECT_NEAR(parting(wall, Vec3d::Up()), 6.0f, 2.0e-2f);
    EXPECT_NEAR(parting(-Vec3d::Up(), Vec3d::Up()), 6.0f, 2.0e-2f);
}
