// The static geometry a body meets: the level's, or one local collision set in its place,
// from the next step on whether the body is falling, at rest or asleep.

#include "ContactScene.h"
#include "LinkCrossingHost.h"

#include <world/WorldGravity.h>

#include <gtest/gtest.h>

#include <physics/CharacterMover.h>
#include <physics/PhysicsQueries.h>
#include <physics/SensorOverlaps.h>

namespace
{
using namespace ContactScene;

constexpr EntityId kOther{ 3, 1 };
constexpr StaticCollisionSource kLevel{};
constexpr StaticCollisionSource kNothing{ .UsesLocalSet = true };

StaticCollisionSource SetOf(PhysicsBodyId body)
{
    return StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = body };
}

// A local collision set that is one floor, its top at `top`.
BodyDesc SetFloor(float top)
{
    BodyDesc desc = Ground(EntityId{});
    desc.Position.Y = top - 0.5f;
    desc.Layer = CollisionLayer::LocalCollision;
    return desc;
}

bool IsFalling(const PhysicsWorld& world, PhysicsBodyId body)
{
    return world.GetLinearVelocity(body).Y < -0.9f * 9.81f * kDt;
}

// The level's floor at 0, and two apertures' sets below it at -3 and -6.
struct Floors
{
    PhysicsWorld World;
    PhysicsBodyId Level = World.AddBody(Ground());
    PhysicsBodyId Near = World.AddBody(SetFloor(-3.0f));
    PhysicsBodyId Far = World.AddBody(SetFloor(-6.0f));
    PhysicsBodyId Box = World.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));

    void Settle(bool asleep)
    {
        StepTimes(World, asleep ? 180 : 10);
        ASSERT_EQ(World.IsBodyActive(Box), !asleep);
    }
};

class StaticCollisionAtRest : public testing::TestWithParam<bool>
{
};
INSTANTIATE_TEST_SUITE_P(AwakeAndAsleep, StaticCollisionAtRest, testing::Bool(),
                         [](const auto& asleep) { return asleep.param ? "Asleep" : "Awake"; });
} // namespace

TEST(BodyStaticCollision, ABodyMeetsTheLevelAndNoSetUntilToldOtherwise)
{
    Floors floors;
    const PhysicsBodyId below = floors.World.AddBody(Crate(Vec3d(5.0f, -2.5f, 0.0f), kOther));
    EXPECT_EQ(floors.World.GetBodyStaticCollision(floors.Box), kLevel);
    StepTimes(floors.World, 120);
    EXPECT_NEAR(Height(floors.World, floors.Box), 0.5f, 0.03f);
    EXPECT_LT(Height(floors.World, below), -10.0f);
}

TEST(BodyStaticCollision, ABodyMeetsTheSetItNamesAndNeitherTheLevelNorAnotherSet)
{
    Floors floors;
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(floors.Far));
    EXPECT_EQ(floors.World.GetBodyStaticCollision(floors.Box), SetOf(floors.Far));
    const std::vector<ContactEvent> events = StepEvents(floors.World, 180);
    EXPECT_NEAR(Height(floors.World, floors.Box), -5.5f, 0.03f);
    EXPECT_EQ(Count(events, ContactTransition::Began), 1) << "only the set it names";
}

TEST(BodyStaticCollision, ASourceWithNoSetHoldsNothing)
{
    Floors floors;
    floors.World.SetBodyStaticCollision(floors.Box, kNothing);
    StepTimes(floors.World, 180);
    EXPECT_LT(Height(floors.World, floors.Box), -10.0f);
}

TEST_P(StaticCollisionAtRest, AChangeActsInTheNextStep)
{
    Floors floors;
    floors.Settle(GetParam());
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(floors.Near));
    const std::vector<ContactEvent> first = StepEvents(floors.World, 1);
    EXPECT_TRUE(IsFalling(floors.World, floors.Box));
    EXPECT_EQ(Count(first, ContactTransition::Ended), 1);

    StepTimes(floors.World, GetParam() ? 240 : 55);
    ASSERT_NEAR(Height(floors.World, floors.Box), -2.5f, 0.03f);
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(floors.Far));
    floors.World.Step(kDt);
    EXPECT_TRUE(IsFalling(floors.World, floors.Box)) << "from one set to another";
}

TEST_P(StaticCollisionAtRest, GoingBackToTheLevelMeetsItAgain)
{
    Floors floors;
    const PhysicsBodyId coincident = floors.World.AddBody(SetFloor(0.0f));
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(coincident));
    floors.Settle(GetParam());
    ASSERT_NEAR(Height(floors.World, floors.Box), 0.5f, 0.03f);

    floors.World.SetBodyStaticCollision(floors.Box, kLevel);
    EXPECT_TRUE(floors.World.IsBodyActive(floors.Box));
    floors.World.RemoveBody(coincident);
    StepTimes(floors.World, 60);
    EXPECT_NEAR(Height(floors.World, floors.Box), 0.5f, 0.03f);
}

TEST_P(StaticCollisionAtRest, RemovingTheSetABodyRestsOnDropsItPastTheLevel)
{
    Floors floors;
    const PhysicsBodyId coincident = floors.World.AddBody(SetFloor(0.0f));
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(coincident));
    floors.Settle(GetParam());

    floors.World.RemoveBody(coincident);
    EXPECT_EQ(floors.World.GetBodyStaticCollision(floors.Box), kNothing);
    floors.World.Step(kDt);
    EXPECT_TRUE(IsFalling(floors.World, floors.Box));
}

TEST(BodyStaticCollision, AskingForWhatAlreadyHoldsWakesNothing)
{
    Floors floors;
    floors.Settle(true);
    floors.World.SetBodyStaticCollision(floors.Box, kLevel);
    floors.World.SetBodyStaticCollision(floors.Box, StaticCollisionSource{ .LocalSet = floors.Near });
    EXPECT_FALSE(floors.World.IsBodyActive(floors.Box));
}

TEST(BodyStaticCollision, WhatDoesNotMoveHasNoChoice)
{
    Floors floors;
    const PhysicsBodyId gone = floors.World.AddBody(Crate(Vec3d(0.0f, 5.0f, 0.0f), kOther));
    floors.World.RemoveBody(gone);
    for (const PhysicsBodyId body : { floors.Level, floors.Near, gone, PhysicsBodyId{} })
    {
        floors.World.SetBodyStaticCollision(body, SetOf(floors.Far));
        EXPECT_EQ(floors.World.GetBodyStaticCollision(body), kLevel);
    }
    StepTimes(floors.World, 30);
    EXPECT_NEAR(Height(floors.World, floors.Box), 0.5f, 0.03f);
}

TEST(BodyStaticCollision, ASweptBodyStopsAtItsSetAndPassesTheLevel)
{
    const auto reached = [](bool meetsSet) {
        PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Zero() });
        BodyDesc wall = Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.05f, 5.0f, 5.0f)),
                              Vec3d::Zero());
        (void)world.AddBody(wall);
        wall.Layer = CollisionLayer::LocalCollision;
        wall.Position.X = 1.0f;
        const PhysicsBodyId set = world.AddBody(wall);
        BodyDesc desc = Solid(kMover, BodyMotion::Dynamic, CollisionShape::MakeSphere(0.1f), Vec3d(-1.0f, 0.0f, 0.0f));
        desc.MotionQuality = BodyMotionQuality::Swept;
        const PhysicsBodyId ball = world.AddBody(desc);
        world.SetLinearVelocity(ball, Vec3d(400.0f, 0.0f, 0.0f));
        world.SetBodyStaticCollision(ball, meetsSet ? SetOf(set) : kNothing);
        world.Step(kDt);
        return world.GetBodyTransform(ball).Position.X;
    };

    EXPECT_NEAR(reached(true), 0.85f, 0.05f);
    EXPECT_GT(reached(false), 5.0f);
}

TEST(BodyStaticCollision, BodiesOfDifferentSourcesStillMeetEachOther)
{
    Floors floors;
    const PhysicsBodyId plain = floors.World.AddBody(Crate(Vec3d(0.0f, 1.5f, 0.0f), kOther));
    const PhysicsBodyId coincident = floors.World.AddBody(SetFloor(0.0f));
    const PhysicsBodyId top = floors.World.AddBody(Crate(Vec3d(0.0f, 2.5f, 0.0f), EntityId{ 4, 1 }));
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(coincident));
    floors.World.SetBodyStaticCollision(top, SetOf(floors.Far));
    StepTimes(floors.World, 60);
    EXPECT_NEAR(Height(floors.World, plain), 1.5f, 0.03f);
    EXPECT_NEAR(Height(floors.World, top), 2.5f, 0.04f);
}

TEST(BodyStaticCollision, AnExclusionAndASourceHoldTogether)
{
    Floors floors;
    const PhysicsBodyId other = floors.World.AddBody(Crate(Vec3d(0.0f, 1.5f, 0.0f), kOther));
    for (const PhysicsBodyId body : { floors.Box, other })
        floors.World.SetBodyStaticCollision(body, SetOf(floors.Near));
    floors.World.ExcludePair(floors.Box, other);
    StepTimes(floors.World, 90);
    EXPECT_NEAR(Height(floors.World, floors.Box), -2.5f, 0.03f);
    EXPECT_NEAR(Height(floors.World, other), -2.5f, 0.03f);

    floors.World.ExcludePair(floors.Box, floors.Near);
    floors.World.Step(kDt);
    EXPECT_TRUE(IsFalling(floors.World, floors.Box)) << "excluded from the set it names";
    floors.World.IncludePair(floors.Box, other);
    EXPECT_EQ(floors.World.GetBodyStaticCollision(other), SetOf(floors.Near)) << "the pair ending leaves the source";
}

TEST(BodyStaticCollision, ALaterBodyWithTheSameIdInheritsNoSource)
{
    Floors floors;
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(floors.Near));
    floors.World.RemoveBody(floors.Box);
    PhysicsBodyId later = floors.World.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    for (int made = 0; made < 1000 && later != floors.Box; ++made)
    {
        floors.World.RemoveBody(later);
        later = floors.World.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    }
    ASSERT_EQ(later, floors.Box);
    EXPECT_EQ(floors.World.GetBodyStaticCollision(later), kLevel);
    StepTimes(floors.World, 30);
    EXPECT_NEAR(Height(floors.World, later), 0.5f, 0.03f);
}

TEST(BodyStaticCollision, CharactersQueriesAndSensorsStillFindABodyAtASet)
{
    Floors floors;
    const PhysicsBodyId coincident = floors.World.AddBody(SetFloor(0.0f));
    floors.World.SetBodyStaticCollision(floors.Box, SetOf(coincident));
    BodyDesc sensor;
    sensor.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    sensor.UserData = PackEntity(kOther);
    (void)floors.World.AddBody(sensor);
    floors.World.Step(kDt);

    SensorOverlaps overlaps;
    overlaps.Begin();
    floors.World.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ kOther, kMover }));

    const Vec3d down(0.0f, -1.0f, 0.0f);
    const PhysicsQueryFilter solid{ .IncludeTriggers = false };
    EXPECT_EQ(PhysicsQueries(floors.World).Raycast(Vec3d(0.0f, 5.0f, 0.0f), down, 10.0f, solid).Entity, kMover);

    CharacterMover mover(floors.World, CharacterMoverConfig{}, Vec3d(0.0f, 2.1f, 0.0f));
    CharacterMoveRequest fall(Gravity{}.Acceleration(), Vec3d::Up());
    fall.Velocity = Vec3d(0.0f, -20.0f, 0.0f);
    fall.DeltaSeconds = kDt;
    const CharacterMoveResult landed = mover.Move(fall);
    EXPECT_EQ(landed.Support.Surface, kMover);
}

// A door set flat on a solid wall: only the aperture's set lets a body into the opening,
// and it puts the far side's floor there.
TEST(BodyStaticCollision, ABallRollsThroughAnOpeningOntoTheFarSidesFloor)
{
    using namespace LinkCrossingTest;
    const auto rolled = [](bool usesSet) {
        DoorWorld fx(Around::FlushWalls);
        (void)fx.Sets.BuildPending();
        const PhysicsBodyId ball = fx.Physics.AddBody(
            Solid(kMover, BodyMotion::Dynamic, CollisionShape::MakeSphere(0.2f), Vec3d(0.0f, 0.21f, -1.0f)));
        if (usesSet)
            fx.Physics.SetBodyStaticCollision(ball, fx.Sets.Find({ kDoor, DockSide::A }).value());
        fx.Physics.SetLinearVelocity(ball, Vec3d(0.0f, 0.0f, 3.0f));
        for (int tick = 0; tick < 48; ++tick)
            fx.Physics.Step(ContactScene::kDt);
        return fx.Physics.GetBodyTransform(ball).Position;
    };

    EXPECT_LT(rolled(false).Z, 0.0f) << "the level's wall is solid";
    const Vec3d through = rolled(true);
    EXPECT_GT(through.Z, 0.5f);
    EXPECT_NEAR(through.Y, 0.2f, 0.03f);
}

TEST(BodyStaticCollision, ACrateRestsHalfwayThroughAnOpeningOnBothFloors)
{
    using namespace LinkCrossingTest;
    DoorWorld fx(Around::FlushWalls);
    (void)fx.Sets.BuildPending();
    const PhysicsBodyId box = fx.Physics.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    fx.Physics.SetBodyStaticCollision(box, fx.Sets.Find({ kDoor, DockSide::A }).value());
    StepTimes(fx.Physics, 180);
    const BodyTransform rest = fx.Physics.GetBodyTransform(box);
    EXPECT_NEAR(rest.Position.Y, 0.5f, 0.03f);
    EXPECT_NEAR(rest.Position.Z, 0.0f, 0.01f);
    EXPECT_GT(rest.Rotation.RotateVector(Vec3d::Up()).Y, 0.999f);
    EXPECT_FALSE(fx.Physics.IsBodyActive(box));
}
