// A platform that travels a spline, and who stands on it.

#include "PlatformRide.h"

#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr float kNear = 1e-3f;
const std::vector<SplineKnot> kAhead{ {}, { .Position = Vec3d(0, 0, -10) } };
// A quarter turn to the right, flat.
const std::vector<SplineKnot> kBend{ { .Leave = Vec3d(0, 0, -5.5f) },
                                     { .Position = Vec3d(10, 0, -10), .Arrive = Vec3d(-5.5f, 0, 0) } };

struct TrackRide : PlatformRide
{
    EntityId Track(std::span<const SplineKnot> knots, bool closed = false, const Transform3f& pose = Transform3f::Identity())
    {
        const EntityId track = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(track, LocalTransform{ pose });
        SetSpline(Entities, track, knots, closed);
        return track;
    }

    // Whose top is where its origin is put, a quarter of a metre below it.
    EntityId Follow(EntityId track, SplineFollower follower = {})
    {
        const EntityId platform = Platform(Transform3f::Translation(Vec3d(50, 50, 50)));
        follower.Spline = PersistableRef{ .Entity = track, .Target = {} };
        Entities.AddComponent<SplineFollower>(platform, follower);
        return platform;
    }

    const SplineFollower& Of(EntityId platform) const { return *Entities.TryGet<SplineFollower>(platform); }
    Transform3f PoseOf(EntityId entity) const { return Entities.TryGet<LocalTransform>(entity)->Value; }
    void Run(int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick)
            Tick();
    }
};

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float within = kNear)
{
    EXPECT_LE((actual - expected).Magnitude(), within) << actual.X << ", " << actual.Y << ", " << actual.Z;
}
} // namespace

TEST(SplineFollower, ItTurnsBackStopsStartsAgainOrGoesRound)
{
    TrackRide ride;
    const EntityId open = ride.Track(kAhead);
    const std::vector<SplineKnot> square{ {}, { .Position = Vec3d(0, 0, -5) }, { .Position = Vec3d(5, 0, -5) }, { .Position = Vec3d(5, 0, 0) } };
    const EntityId closed = ride.Track(square, true);
    const auto with = [&](EntityId track, SplineEnd end) {
        return ride.Follow(track, { .Speed = 5.0f, .Acceleration = 0.0f, .AtEnd = end });
    };
    const EntityId back = with(open, SplineEnd::TurnBack);
    const EntityId stop = with(open, SplineEnd::Stop);
    const EntityId again = with(open, SplineEnd::StartAgain);
    const EntityId round = with(closed, SplineEnd::Stop);

    ride.Run(1 + 60);
    for (const EntityId each : { back, stop, again })
        ExpectNear(ride.PoseOf(each).Position, Vec3d(0, 0, -5));
    ride.Run(90);
    ExpectNear(ride.PoseOf(back).Position, Vec3d(0, 0, -7.5f), 0.1f);
    EXPECT_TRUE(ride.Of(back).Backwards);
    ExpectNear(ride.PoseOf(stop).Position, Vec3d(0, 0, -10));
    EXPECT_EQ(ride.Of(stop).CurrentSpeed, 0.0f);
    ExpectNear(ride.PoseOf(again).Position, Vec3d(0, 0, -2.5f));
    ride.Run(120);
    EXPECT_NEAR(ride.Of(round).Distance, std::fmod(5.0 * 4.5, 20.0), 1e-3);
}

// Where it stood in the level is not where it travels from, so nothing between is swept.
TEST(SplineFollower, ItIsPutOnItsSplineAndNotMovedThere)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead, false, Transform3f::Translation(Vec3d(0, -0.25f, 0)));
    const EntityId rider = ride.Character(Vec3d(0, 0, -4));
    const EntityId platform = ride.Follow(track, { .Distance = 4.0, .Moving = false });
    for (int tick = 0; tick < 30; ++tick)
    {
        ride.Tick();
        ASSERT_LT((ride.Feet(rider) - Vec3d(0, 0, -4)).Magnitude(), 0.1f) << "tick " << tick;
    }
    EXPECT_EQ(ride.Support(rider).Surface, platform);
}

TEST(SplineFollower, ItCarriesARiderRoundABendAndUpAndDown)
{
    for (const float climb : { 0.0f, 3.0f, -3.0f })
        for (const SplineFacing facing : { SplineFacing::Own, SplineFacing::Along })
        {
            SCOPED_TRACE(testing::Message() << "climbs " << climb << ", facing " << static_cast<int>(facing));
            TrackRide ride;
            std::vector<SplineKnot> knots = kBend;
            knots[1].Position.Y = climb;
            const EntityId track = ride.Track(knots, false, Transform3f::Translation(Vec3d(0, -0.25f, 0)));
            const EntityId platform = ride.Follow(track, { .AtEnd = SplineEnd::Stop, .Facing = facing, .Moving = false });
            const EntityId rider = ride.Character(Vec3d(0.5f, 0.0f, 0.5f));
            ride.Run(60);
            ASSERT_EQ(ride.Support(rider).Surface, platform);
            ride.Entities.TryGet<SplineFollower>(platform)->Moving = true;
            for (int tick = 0; tick < 700; ++tick)
            {
                ride.Tick();
                ASSERT_EQ(ride.Support(rider).Surface, platform) << "tick " << tick;
            }
            EXPECT_EQ(ride.Of(platform).CurrentSpeed, 0.0f);
            const Vec3d end = ride.PoseOf(platform).Position;
            ExpectNear(end, Vec3d(10, climb - 0.25f, -10));
            const Vec3d from = ride.Feet(rider) - end;
            EXPECT_LT(Vec3d(from.X, 0, from.Z).Magnitude(), 1.5f);
        }
}

TEST(SplineFollower, FacingAlongItTurnsWithTheSplineAndItsRoll)
{
    TrackRide ride;
    std::vector<SplineKnot> knots = kBend;
    knots[1].RollDegrees = 90.0f;
    const EntityId track = ride.Track(knots, false, Transform3f(Vec3d(3, 1, 2), Quatf::FromAxisAngle(Vec3d::Up(), 0.4f), Vec3d(2, 2, 2)));
    const EntityId platform = ride.Follow(track, { .Facing = SplineFacing::Along, .Distance = 1000.0, .Moving = false });
    ride.Run(2);
    const Quatf turn = ride.PoseOf(track).Rotation;
    ExpectNear(ride.PoseOf(platform).Forward(), turn.RotateVector(Vec3d(1, 0, 0)));
    ExpectNear(ride.PoseOf(platform).Up(), turn.RotateVector(Vec3d(0, 0, 1)));
}

TEST(SplineFollower, AScaledSplineIsTravelledAtTheSpeedGiven)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead, false, Transform3f(Vec3d::Zero(), Quatf::Identity(), Vec3d(1, 1, 3)));
    const EntityId platform = ride.Follow(track, { .Speed = 6.0f, .Acceleration = 0.0f });
    ride.Run(1 + 60);
    ExpectNear(ride.PoseOf(platform).Position, Vec3d(0, 0, -6));
}

TEST(SplineFollower, ItFollowsASplineThatMovesAndAChildKeepsItsPlaceInTheWorld)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    const EntityId ship = ride.Platform(Transform3f(Vec3d(0, 9, 0), Quatf::FromAxisAngle(Vec3d::Up(), 1.0f), Vec3d::One()));
    const EntityId child = ride.Follow(track, { .Distance = 5.0, .Moving = false });
    ride.Entities.AddComponent<Parent>(child, Parent{ ship });
    const EntityId other = ride.Follow(track, { .Distance = 5.0, .Moving = false });
    ride.Run(2);
    ride.Entities.TryGet<LocalTransform>(track)->Value.Position = Vec3d(0, 1, 0);
    ride.Run(2);
    ExpectNear(ComposeWorldTransform(ride.Entities, child).Position, Vec3d(0, 1, -5));
    ExpectNear(ride.PoseOf(other).Position, Vec3d(0, 1, -5));
}

TEST(SplineFollower, WithNothingToFollowItStaysAndTakesUpAgain)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    const EntityId platform = ride.Follow(track, { .Distance = 2.0 });
    ride.Run(30);
    const Vec3d left = ride.PoseOf(platform).Position;
    const double distance = ride.Of(platform).Distance;
    ride.Entities.DestroyEntity(track);
    ride.Run(30);
    ExpectNear(ride.PoseOf(platform).Position, left);
    EXPECT_EQ(ride.Of(platform).Distance, distance);
    EXPECT_EQ(ride.Of(platform).CurrentSpeed, 0.0f);

    const EntityId hung = ride.Track(kAhead);
    ride.Entities.AddComponent<Parent>(hung, Parent{ platform });
    ride.Entities.TryGet<SplineFollower>(platform)->Spline = { .Entity = hung, .Target = {} };
    ride.Run(30);
    ExpectNear(ride.PoseOf(platform).Position, left);

    const EntityId dot = ride.Track(std::vector<SplineKnot>(1));
    ride.Entities.TryGet<SplineFollower>(platform)->Spline = { .Entity = dot, .Target = {} };
    ride.Run(3);
    ExpectNear(ride.PoseOf(platform).Position, Vec3d::Zero());
}

// As a save keeps it, or a zone that leaves and comes back.
TEST(SplineFollower, WhatASaveKeepsGoesOnFromWhereItWasAtTheSpeedItHad)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    const EntityId kept = ride.Follow(track, { .Distance = 1.0 });
    ride.Run(60);
    LoggingProvider logging;
    SceneSerializationContext context{ logging };
    context.Purpose = SceneRecordPurpose::Save;
    ComponentSerializer<SplineFollower> serializer;
    JsonWriteArchive written;
    ASSERT_TRUE(serializer.Save(written, kept, ride.Entities, context));
    const JsonValue saved = written.TakeValue();

    const EntityId loaded = ride.Platform(Transform3f::Translation(Vec3d(30, 0, 0)));
    JsonReadArchive read(saved);
    ASSERT_TRUE(serializer.LoadIntoWorld(read, loaded, ride.Entities, context));
    ride.Entities.TryGet<SplineFollower>(loaded)->Spline.Entity = track;
    EXPECT_EQ(ride.Of(loaded).Distance, ride.Of(kept).Distance);
    ride.Entities.TryGet<SplineFollower>(kept)->PutOn = {};
    ride.Run(30);
    ExpectNear(ride.PoseOf(loaded).Position, ride.PoseOf(kept).Position);
    EXPECT_GT(ride.Of(loaded).CurrentSpeed, 1.9f);
}
