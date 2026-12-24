// What a body is and meets, changed while it lives (docs/physics/collision-channels.md, "When").

#include "LinkedBoxes.h"
#include "StruckFigure.h"

#include <physics/CharacterMover.h>
#include <physics/SensorOverlaps.h>

#include <gtest/gtest.h>

#include <vector>

using namespace ContactScene;

namespace
{
constexpr CollisionFilter kPropsPassIt{ .Is = kWorldCollision.Is,
                                        .Meets = kWorldCollision.Meets & ~CollisionChannels::Prop };
constexpr CollisionFilter kInNoOnesWay{ .Is = CollisionChannels::Prop, .Meets = CollisionChannels::Shot };

// A crate asleep on a floor.
struct SleepingCrate
{
    SleepingCrate()
        : Floor(World.AddBody(Ground()))
        , Asleep(World.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f))))
    {
        StepTimes(World, 120);
        EXPECT_FALSE(World.IsBodyActive(Asleep));
    }

    PhysicsWorld World;
    PhysicsBodyId Floor;
    PhysicsBodyId Asleep;
};

// How far it goes when moved down at a metre a second.
double FallenIn(CharacterMover& mover, float seconds)
{
    const double from = mover.GetPosition().Y;
    CharacterMoveRequest request(Vec3d(0.0f, -9.81f, 0.0f), Vec3d::Up());
    request.Velocity = Vec3d(0.0f, -1.0f, 0.0f);
    request.DeltaSeconds = kDt;
    request.AllowGroundSnap = false;
    for (float gone = 0.0f; gone < seconds; gone += kDt)
        (void)mover.Move(request);
    return from - mover.GetPosition().Y;
}
} // namespace

TEST(CollisionFilterChange, ASleepingCrateFallsThroughAFloorThatStopsMeetingIt)
{
    SleepingCrate scene;
    scene.World.SetCollisionFilter(scene.Floor, kPropsPassIt);
    EXPECT_EQ(scene.World.GetCollisionFilter(scene.Floor), kPropsPassIt);
    StepTimes(scene.World, 60);
    EXPECT_LT(Height(scene.World, scene.Asleep), -1.0f);
}

TEST(CollisionFilterChange, ASleepingCrateThatStopsMeetingTheFloorFalls)
{
    SleepingCrate scene;
    scene.World.SetCollisionFilter(scene.Asleep, kInNoOnesWay);
    StepTimes(scene.World, 60);
    EXPECT_LT(Height(scene.World, scene.Asleep), -1.0f);
}

TEST(CollisionFilterChange, GivingABodyTheFilterItHasDoesNothing)
{
    SleepingCrate scene;
    scene.World.SetCollisionFilter(scene.Floor, kWorldCollision);
    EXPECT_FALSE(scene.World.IsBodyActive(scene.Asleep));
    EXPECT_EQ(scene.World.PairFilterCount(), 0u);
}

TEST(CollisionFilterChange, BackToItsDefaultItCostsThePairsNothingAgain)
{
    SleepingCrate scene;
    PhysicsWorld& world = scene.World;
    EXPECT_EQ(world.PairFilterCount(), 0u);
    world.SetCollisionFilter(scene.Floor, kPropsPassIt);
    world.SetCollisionFilter(scene.Asleep, kInNoOnesWay);
    EXPECT_EQ(world.PairFilterCount(), 2u);
    world.SetCollisionFilter(scene.Floor, kWorldCollision);
    world.SetCollisionFilter(scene.Asleep, kPropCollision);
    EXPECT_EQ(world.PairFilterCount(), 0u);
    StepTimes(world, 120);
    EXPECT_NEAR(Height(world, scene.Asleep), 0.5f, 0.05f) << "and they meet as they did";
}

TEST(CollisionFilterChange, BackToItsDefaultABodyKeepsItsOtherRules)
{
    SleepingCrate scene;
    PhysicsWorld& world = scene.World;
    world.ExcludePair(scene.Asleep, scene.Floor);
    const std::uint32_t excluded = world.PairFilterCount();
    world.SetCollisionFilter(scene.Asleep, kInNoOnesWay);
    world.SetCollisionFilter(scene.Asleep, kPropCollision);
    EXPECT_EQ(world.PairFilterCount(), excluded);
    StepTimes(world, 60);
    EXPECT_LT(Height(world, scene.Asleep), -1.0f) << "still excluded from the floor";
}

// Only what named the set rests on it, however much of the level is inside its bounds.
TEST(CollisionFilterChange, ALocalSetThatStopsMeetingPropsDropsThoseThatNamedItAndDisturbsNoOther)
{
    SleepingCrate scene;
    BodyDesc floor = Ground();
    floor.Layer = CollisionLayer::LocalCollision;
    const PhysicsBodyId set = scene.World.AddBody(floor);
    const PhysicsBodyId named = scene.World.AddBody(Crate(Vec3d(3.0f, 0.5f, 0.0f)));
    scene.World.SetBodyStaticCollision(named, { .UsesLocalSet = true, .LocalSet = set });
    StepTimes(scene.World, 120);
    ASSERT_FALSE(scene.World.IsBodyActive(named));
    ASSERT_FALSE(scene.World.IsBodyActive(scene.Asleep));

    scene.World.SetCollisionFilter(set, kPropsPassIt);
    EXPECT_FALSE(scene.World.IsBodyActive(scene.Asleep));
    StepTimes(scene.World, 60);
    EXPECT_LT(Height(scene.World, named), -1.0f);
}

// Neither a character's capsule nor a body made of parts has anything on it to wake, or a pair to be asked about.
TEST(CollisionFilterChange, WhatTheStepDoesNotCollideWakesNothingAndCostsNothing)
{
    SleepingCrate scene;
    CharacterMoverConfig config;
    config.Owner = kMover;
    const CharacterMover mover(scene.World, config, Vec3d(0.0f, 1.9f, 0.0f));
    const PhysicsBodyId figure = StruckFigure::AddFigure(scene.World);
    for (const PhysicsBodyId body : { mover.Body(), figure })
    {
        scene.World.SetCollisionFilter(body, { .Is = CollisionChannels::Character, .Meets = CollisionChannels::Sight });
        EXPECT_FALSE(scene.World.IsBodyActive(scene.Asleep));
    }
    EXPECT_EQ(scene.World.PairFilterCount(), 0u);
    EXPECT_FALSE(StruckFigure::RayAt(scene.World, StruckFigure::kChest, { .Collision = kShotQuery }).Hit);
    EXPECT_TRUE(StruckFigure::RayAt(scene.World, StruckFigure::kChest, { .Collision = kSightQuery }).Hit);
}

TEST(CollisionFilterChange, ACharactersBodyTakesItsMovementAndWhatSensesItWithIt)
{
    constexpr std::uint32_t kGlass = 1u << kFirstGameCollisionChannel;
    constexpr CollisionFilter onGlassAlone{ .Is = CollisionChannels::Character, .Meets = kGlass };
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc sensor = Solid({ 60, 1 }, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(9.0f, 9.0f, 9.0f)), Vec3d::Zero());
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    (void)world.AddBody(sensor);
    CharacterMoverConfig config;
    config.Owner = kMover;
    CharacterMover mover(world, config, Vec3d(0.0f, 0.95f, 0.0f));
    const auto sensed = [&](std::uint64_t tick) {
        SensorOverlaps overlaps;
        overlaps.Begin();
        mover.ObserveSensors(kMover, overlaps);
        EXPECT_TRUE(overlaps.Commit(tick));
        return !overlaps.Occurrences().empty();
    };
    EXPECT_LT(FallenIn(mover, 0.5f), 0.1) << "it stands on the ground";
    EXPECT_TRUE(sensed(1));

    world.SetCollisionFilter(mover.Body(), onGlassAlone);
    EXPECT_GT(FallenIn(mover, 0.5f), 0.4) << "what stops it is what its body meets";
    EXPECT_FALSE(sensed(2));
}

TEST(CollisionFilterChange, WhatSticksOutOfALinkTakesItAtOnce)
{
    using namespace LinkCrossingTest;
    LinkedBoxes rooms(WallsTurned(90.0f));
    const Vec3d half(0.25f, 0.25f, 0.65f);
    const EntityId crate = rooms.Add({ .At = Vec3d(0.0f, 0.0f, 0.5f - half.Z), .Half = half });
    rooms.Step(2);
    ASSERT_EQ(rooms.Physics.LinkImageCount(), 1u);
    const auto struck = [&](CollisionFilter query) {
        return PhysicsQueries(rooms.Physics)
            .Raycast(rooms.InTheHall(Vec3d(0.0f, 0.0f, -3.0f)),
                     rooms.Faces.HallRotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)), 2.9f, { .Collision = query })
            .Hit;
    };
    ASSERT_TRUE(struck(kShotQuery));
    rooms.Physics.SetCollisionFilter(rooms.BodyOf(crate),
                                     { .Is = CollisionChannels::Prop,
                                       .Meets = kPropCollision.Meets & ~CollisionChannels::Shot });
    EXPECT_FALSE(struck(kShotQuery));
    EXPECT_TRUE(struck(kSightQuery));
}
