// A body made of parts is there for queries alone: what each kind of query strikes, where its parts are once they
// have moved, and what it leaves undisturbed (docs/physics/rigid-bodies.md, "A body made of parts").

#include "StruckFigure.h"

#include <physics/CharacterMover.h>
#include <physics/SensorOverlaps.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

using namespace ContactScene;
using namespace StruckFigure;

namespace
{
enum class Struck
{
    Nothing,
    Capsule,
    Part,
};

// Someone whose capsule is around their parts, of one entity.
struct Someone
{
    explicit Someone(CollisionFilter capsule)
        : Capsule(World, ConfigOf(capsule), Vec3d(0.0f, 0.9f, 0.0f))
        , Figure(AddFigure(World))
    {
    }

    static CharacterMoverConfig ConfigOf(CollisionFilter collision)
    {
        CharacterMoverConfig config;
        config.Owner = kStruck;
        config.Collision = collision;
        return config;
    }

    PhysicsWorld World;
    CharacterMover Capsule;
    PhysicsBodyId Figure;
};

constexpr CollisionFilter kPassedByShots{ .Is = kCharacterCollision.Is,
                                          .Meets = kCharacterCollision.Meets & ~CollisionChannels::Shot };

template <typename Hit>
Struck WhatStruck(const Hit& hit)
{
    if (!hit.Hit)
        return Struck::Nothing;
    EXPECT_EQ(hit.Entity, kStruck);
    return hit.Region.IsValid() ? Struck::Part : Struck::Capsule;
}
} // namespace

TEST(BodyOfParts, EachKindOfQueryStrikesWhatItsFilterMeets)
{
    struct Case
    {
        const char* Name;
        PhysicsQueryFilter Filter;
        CollisionFilter Capsule;
        Struck AtTheChest;
        Struck BetweenTheLegs;
    };
    const Case cases[] = {
        { "characters left out", { .IncludeCharacters = false }, kCharacterCollision, Struck::Nothing, Struck::Nothing },
        { "characters left out, by a shot", { .IncludeCharacters = false, .Collision = kShotQuery }, kPassedByShots,
          Struck::Nothing, Struck::Nothing },
        { "any channel", {}, kCharacterCollision, Struck::Capsule, Struck::Capsule },
        { "any channel, past shots", {}, kPassedByShots, Struck::Capsule, Struck::Capsule },
        { "sight", { .Collision = kSightQuery }, kCharacterCollision, Struck::Capsule, Struck::Capsule },
        { "sight, past shots", { .Collision = kSightQuery }, kPassedByShots, Struck::Capsule, Struck::Capsule },
        { "a shot at the capsule", { .Collision = kShotQuery }, kCharacterCollision, Struck::Capsule, Struck::Capsule },
        { "a shot at the parts", { .Collision = kShotQuery }, kPassedByShots, Struck::Part, Struck::Nothing },
    };
    for (const Case& expected : cases)
    {
        SCOPED_TRACE(expected.Name);
        const Someone someone(expected.Capsule);
        const PhysicsWorld& world = someone.World;
        EXPECT_EQ(WhatStruck(RayAt(world, kChest, expected.Filter)), expected.AtTheChest);
        EXPECT_EQ(WhatStruck(BallAt(world, kChest, expected.Filter)), expected.AtTheChest);
        EXPECT_EQ(WhatStruck(RayAt(world, kBetweenTheLegs, expected.Filter)), expected.BetweenTheLegs);
        EXPECT_EQ(WhatStruck(BallAt(world, kBetweenTheLegs, expected.Filter)), expected.BetweenTheLegs);

        const std::vector<EntityId> once{ kStruck };
        const std::vector<EntityId> none;
        EXPECT_EQ(Touching(world, kChest, 0.3f, expected.Filter),
                  expected.AtTheChest == Struck::Nothing ? none : once);
        EXPECT_EQ(Touching(world, kBetweenTheLegs, 0.05f, expected.Filter),
                  expected.BetweenTheLegs == Struck::Nothing ? none : once);
    }
}

TEST(BodyOfParts, AHitNamesTheRegionStruck)
{
    PhysicsWorld world;
    (void)AddFigure(world);
    const struct { Vec3d At; GameplayTagId Region; } aimed[] = {
        { kLeftLeg, kLeg }, { kRightLeg, kLeg }, { kChest, kTorso }, { kFace, kHead } };
    for (const auto& [at, region] : aimed)
    {
        EXPECT_EQ(RayAt(world, at).Region, region);
        EXPECT_EQ(BallAt(world, at).Region, region);
    }

    (void)world.AddBody(Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)),
                              Vec3d(20.0f, 0.0f, 0.0f)));
    const RaycastHit wall = RayAt(world, Vec3d(20.0f, 0.0f, 0.0f));
    EXPECT_EQ(wall.Entity, kGround);
    EXPECT_FALSE(wall.Region.IsValid()) << "a body that is one shape has none";
}

// The body stands still while a part leaves, then goes far away and turns.
TEST(BodyOfParts, PartsAreWhereTheyWerePutAndNoLongerWhereTheyWere)
{
    PhysicsWorld world;
    const std::vector<BodyPart> parts = Parts();
    const PhysicsBodyId body = AddFigure(world);

    std::vector<Transform3f> flung = PlacesOf(parts);
    flung[3].Position = Vec3d(30.0f, 1.65f, 0.0f);
    world.PlaceBodyOfParts(body, Vec3d::Zero(), Quatf::Identity(), flung);
    const RaycastHit head = RayAt(world, flung[3].Position);
    EXPECT_EQ(head.Region, kHead) << "the parts reach past the bounds the body had";
    EXPECT_NEAR(head.Distance, 5.0f - kHeadRadius, 1e-3f);
    EXPECT_FALSE(RayAt(world, kFace).Hit);
    EXPECT_EQ(RayAt(world, kChest).Region, kTorso);

    const Vec3d far(400.0f, 20.0f, -300.0f);
    const Quatf turned = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> / 2.0f);
    world.PlaceBodyOfParts(body, far, turned, PlacesOf(parts));
    for (const BodyPart& part : parts)
        EXPECT_EQ(RayAt(world, far + turned.RotateVector(part.Place.Position)).Region, part.Region);
    EXPECT_NEAR(RayAt(world, far + kChest).Distance, 5.0f - 0.2f, 1e-3f) << "the chest's side, a quarter turn on";
    for (const Vec3d& was : { kLeftLeg, kChest, flung[3].Position })
        EXPECT_FALSE(RayAt(world, was).Hit);
}

TEST(BodyOfParts, AShapesOwnCentreAndTurnAreKept)
{
    PhysicsWorld world;
    CollisionShape forearm = CollisionShape::MakeCapsule(0.05f, 0.3f);
    forearm.Center = Vec3d(0.5f, 0.0f, 0.0f);
    forearm.Orientation = Quatf::FromAxisAngle(kAhead, std::numbers::pi_v<float> / 2.0f);
    const BodyPart part[] = { { .Shape = forearm, .Place = At(Vec3d(0.0f, 1.0f, 0.0f)), .Region = kLeg } };
    const PhysicsBodyId body = world.AddBodyOfParts({ .Parts = part });
    for (const float along : { 0.2f, 0.8f })
        EXPECT_TRUE(RayAt(world, Vec3d(along, 1.0f, 0.0f)).Hit) << along;

    const Transform3f upright[] = { At(Vec3d(0.0f, 1.0f, 0.0f), forearm.Orientation) };
    world.PlaceBodyOfParts(body, Vec3d::Zero(), Quatf::Identity(), upright);
    EXPECT_FALSE(RayAt(world, Vec3d(0.8f, 1.0f, 0.0f)).Hit);
    for (const float up : { 0.2f, 0.8f })
        EXPECT_TRUE(RayAt(world, Vec3d(0.0f, 1.0f + up, 0.0f)).Hit) << up;
}

TEST(BodyOfParts, AScaleScalesThePartAndNothingIsStruckByNothing)
{
    PhysicsWorld world;
    const std::vector<BodyPart> parts = Parts();
    const PhysicsBodyId body = AddFigure(world);
    const auto depthOfHeadAt = [&](float scale) -> std::optional<float> {
        std::vector<Transform3f> places = PlacesOf(parts);
        places[3] = At(kFace, Quatf::Identity(), scale);
        world.PlaceBodyOfParts(body, Vec3d::Zero(), Quatf::Identity(), places);
        EXPECT_EQ(RayAt(world, kChest).Region, kTorso) << "the others are as they were";
        const RaycastHit hit = RayAt(world, kFace);
        return hit.Hit ? std::optional(5.0f - hit.Distance) : std::nullopt;
    };
    EXPECT_NEAR(depthOfHeadAt(3.0f).value_or(0.0f), 3.0f * kHeadRadius, 1e-3f);
    EXPECT_NEAR(depthOfHeadAt(0.5f).value_or(0.0f), 0.5f * kHeadRadius, 1e-3f);
    EXPECT_FALSE(depthOfHeadAt(0.0f).has_value());
    EXPECT_NEAR(depthOfHeadAt(1.0f).value_or(0.0f), kHeadRadius, 1e-3f) << "scaled from what it was made with";
}

TEST(BodyOfParts, PartsThatMakeNoBodyAreRefusedAndSaid)
{
    PhysicsWorld world;
    const BodyPart ball{ .Shape = CollisionShape::MakeSphere(0.1f) };
    BodyPart flat = ball;
    flat.Shape.Radius = 0.0f;
    const std::vector<BodyPart> most(kMostBodyParts, ball);
    const std::vector<BodyPart> tooMany(kMostBodyParts + 1, ball);
    const std::vector<BodyPart> oneFlat{ ball, flat };

    EXPECT_EQ(FaultOf(most), BodyPartsFault::None);
    EXPECT_TRUE(world.AddBodyOfParts({ .Parts = most }).IsValid());

    const struct { std::span<const BodyPart> Parts; BodyPartsFault Fault; } refused[] = {
        { {}, BodyPartsFault::NoParts }, { tooMany, BodyPartsFault::TooManyParts }, { oneFlat, BodyPartsFault::Shape } };
    for (const auto& [parts, fault] : refused)
    {
        EXPECT_EQ(FaultOf(parts), fault);
        EXPECT_FALSE(DescribeBodyPartsFault(fault).empty());
#ifdef NDEBUG
        EXPECT_FALSE(world.AddBodyOfParts({ .Parts = parts }).IsValid());
#else
        EXPECT_DEATH((void)world.AddBodyOfParts({ .Parts = parts }), "A body of parts needs");
#endif
    }
    EXPECT_EQ(world.BodyCount(), 1u);
}

TEST(BodyOfParts, AWorldFullOfBodiesCountsTheOneItRefused)
{
    PhysicsWorld world(PhysicsWorldConfig{ .MaxBodies = 1 });
    const PhysicsBodyId first = AddFigure(world);
    ASSERT_TRUE(first.IsValid());
    EXPECT_FALSE(AddFigure(world, Vec3d(5.0f, 0.0f, 0.0f)).IsValid());
    EXPECT_EQ(world.GetCapacityFailures().BodiesRefused, 1u);
    world.RemoveBody(first);
    EXPECT_FALSE(RayAt(world, kChest).Hit);
    EXPECT_TRUE(AddFigure(world).IsValid());
}

TEST(BodyOfParts, WhatSleepsBesideItSleepsOn)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.5f, 0.5f, 0.0f)));
    StepTimes(world, 120);
    ASSERT_FALSE(world.IsBodyActive(crate));
    const BodyTransform rested = world.GetBodyTransform(crate);

    const PhysicsBodyId body = AddFigure(world);
    std::vector<Transform3f> places = PlacesOf(Parts());
    for (int tick = 0; tick < 60; ++tick)
    {
        // Through the crate and back out of it, the body and its parts both.
        const float swing = 0.4f * std::sin(static_cast<float>(tick) * 0.2f);
        places[0].Position.X = kLeftLeg.X + swing;
        world.PlaceBodyOfParts(body, Vec3d(swing, 0.0f, 0.0f), Quatf::Identity(), places);
        world.Step(kDt);
        ASSERT_FALSE(world.IsBodyActive(crate)) << "woken at tick " << tick;
    }
    world.RemoveBody(body);
    EXPECT_FALSE(world.IsBodyActive(crate)) << "nothing rested on what has gone";
    EXPECT_EQ(world.GetBodyTransform(crate).Position, rested.Position);
}

// Placed again each tick in the way of a crate that flies through it, on channels that meet the crate's.
TEST(BodyOfParts, WhatTheStepMovesGoesThroughIt)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(-3.0f, 1.15f, 0.0f)));
    const PhysicsBodyId body = AddFigure(world, Vec3d::Zero(), kPropCollision);
    world.SetLinearVelocity(crate, Vec3d(6.0f, 0.0f, 0.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        world.PlaceBodyOfParts(body, Vec3d::Zero(), Quatf::Identity(), PlacesOf(Parts()));
        const std::vector<ContactEvent> events = StepEvents(world, 1);
        EXPECT_TRUE(events.empty());
    }
    EXPECT_NEAR(world.GetBodyTransform(crate).Position.X, 3.0f, 1e-3f);
}

// The one it belongs to, whose channels its own are measured against like anyone's.
TEST(BodyOfParts, ACharacterWalksThroughItUnlessItsChannelsMeetTheirs)
{
    for (const CollisionFilter collision : { kShotTargetCollision, kCharacterCollision })
    {
        PhysicsWorld world(Weightless());
        CharacterMover walker(world, Someone::ConfigOf(kCharacterCollision), Vec3d(-2.0f, 0.9f, 0.0f));
        (void)AddFigure(world, Vec3d::Zero(), collision);
        for (int tick = 0; tick < 60; ++tick)
        {
            world.Step(kDt);
            CharacterMoveRequest request(Vec3d::Zero(), Vec3d::Up());
            request.Velocity = Vec3d(4.0f, 0.0f, 0.0f);
            request.DeltaSeconds = kDt;
            (void)walker.Move(request);
        }
        if (collision == kShotTargetCollision)
            EXPECT_NEAR(walker.GetPosition().X, 2.0f, 0.01f);
        else
            EXPECT_LT(walker.GetPosition().X, -0.4f);
    }
}

TEST(BodyOfParts, ASensorDoesNotSenseIt)
{
    PhysicsWorld world;
    BodyDesc sensor = Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f)), Vec3d::Zero());
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    (void)world.AddBody(sensor);
    (void)AddFigure(world, Vec3d::Zero(), kPropCollision);
    SensorOverlaps overlaps;
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    EXPECT_TRUE(overlaps.Occurrences().empty());
}
