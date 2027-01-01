// A platform that travels a spline, and who stands on it.

#include "PlatformRide.h"

#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/PhysicsBodyLink.h>
#include <spline/SplineFollowVerbs.h>
#include <spline/SplineStops.h>
#include <time/ActorTimeLeases.h>
#include <world/relocation/Relocation.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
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
        Entities.AddComponent<WorldTransform>(track, WorldTransform{ pose });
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

    std::uint32_t TimesPlaced(EntityId platform) const { return RelocationSerialOf(Entities, platform); }
    float SpeedOfBody(EntityId platform)
    {
        const PhysicsBodyId body = Entities.TryGet<PhysicsBodyLink>(platform)->Body;
        return Schedule.Get<PhysicsStepSystem>()->GetSimulation().GetLinearVelocity(body).Magnitude();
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

// Moved there in one tick, it would fling whatever it met on the way.
TEST(SplineFollower, ItIsPlacedOnWhatItHasNotFollowedYetAndOnAnotherLap)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    const EntityId far = ride.Track(kAhead, false, Transform3f::Translation(Vec3d(40, 0, 0)));
    const EntityId platform = ride.Follow(track, { .Distance = 2.0, .Moving = false });
    const EntityId ship = ride.Platform(Transform3f::Translation(Vec3d(0, 30, 0)));
    const EntityId child = ride.Follow(track, { .Distance = 2.0, .Moving = false });
    ride.Entities.AddComponent<Parent>(child, Parent{ ship });
    ride.Run(3);
    const auto expectPlacedAt = [&](const Vec3d& place, auto&& change) {
        const std::uint32_t before = ride.TimesPlaced(platform);
        const std::uint32_t childBefore = ride.TimesPlaced(child);
        change();
        ride.Tick();
        ExpectNear(ride.PoseOf(platform).Position, place);
        EXPECT_LT(ride.SpeedOfBody(platform), 0.01f);
        EXPECT_EQ(ride.TimesPlaced(platform), before + 1);
        EXPECT_EQ(ride.TimesPlaced(child), childBefore + 1);
        ride.Run(3);
        EXPECT_EQ(ride.TimesPlaced(platform), before + 1) << "once";
    };
    const auto both = [&](auto&& change) {
        for (const EntityId each : { platform, child })
            change(*ride.Entities.TryGet<SplineFollower>(each));
    };
    expectPlacedAt(Vec3d(40, 0, -2), [&] { both([&](SplineFollower& each) { each.Spline.Entity = far; }); });
    expectPlacedAt(Vec3d(40, 20, -2), [&] {
        SetSpline(ride.Entities, far, std::vector<SplineKnot>{ { .Position = Vec3d(0, 20, 0) }, { .Position = Vec3d(0, 20, -9) } }, false);
    });
    expectPlacedAt(Vec3d(-7, 20, -2), [&] { ASSERT_EQ(PlaceEntity(ride.Entities, far, Vec3d(-7, 0, 0)), PlacementOutcome::Placed); });
    expectPlacedAt(Vec3d(-7, 20, -0.02f), [&] {
        both([](SplineFollower& each) {
            each = { .Spline = each.Spline, .Speed = 1.2f, .Acceleration = 0.0f, .AtEnd = SplineEnd::StartAgain, .Distance = 9.0, .PutOn = each.PutOn };
        });
    });
}

TEST(SplineFollower, ItTravelsOnWhileItsSplineIsSetAgainEachTick)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    const EntityId platform = ride.Follow(track, { .Speed = 3.0f, .Acceleration = 0.0f });
    ride.Tick();
    for (int tick = 0; tick < 60; ++tick)
    {
        SetSpline(ride.Entities, track, kAhead, false);
        ride.Tick();
    }
    ExpectNear(ride.PoseOf(platform).Position, Vec3d(0, 0, -3));
}

TEST(SplineFollower, ADistancePastTheEndGoesRoundAClosedSpline)
{
    TrackRide ride;
    const std::vector<SplineKnot> there{ {}, { .Position = Vec3d(0, 0, -5) } };
    const EntityId round = ride.Track(there, true);
    const EntityId past = ride.Follow(round, { .Distance = 13.0, .Moving = false });
    const EntityId before = ride.Follow(round, { .Distance = -7.0, .Moving = false });
    ride.Run(2);
    ExpectNear(ride.PoseOf(past).Position, Vec3d(0, 0, -3));
    ExpectNear(ride.PoseOf(before).Position, Vec3d(0, 0, -3));
}

TEST(SplineFollower, OneThatStandsAtTheEndWaitsThereToStartAgain)
{
    TrackRide ride;
    const EntityId platform =
        ride.Follow(ride.Track(kAhead), { .AtEnd = SplineEnd::StartAgain, .Distance = 50.0, .Moving = false });
    ride.Run(10);
    ExpectNear(ride.PoseOf(platform).Position, Vec3d(0, 0, -10));
}

TEST(SplineFollower, NumbersThatAreNoneCountAsNothing)
{
    const float infinite = std::numeric_limits<float>::infinity();
    const float none = std::numeric_limits<float>::quiet_NaN();
    TrackRide ride;
    const EntityId round = ride.Track(std::vector<SplineKnot>{ {}, { .Position = Vec3d(0, 0, -5) }, { .Position = Vec3d(5, 0, -5) } }, true);
    std::vector<EntityId> followers;
    for (const float speed : { infinite, none, -3.0f })
        for (const float acceleration : { 0.0f, infinite, none, -1.0f })
            followers.push_back(ride.Follow(round, { .Speed = speed, .Acceleration = acceleration, .Distance = none }));
    ride.Run(5);
    for (const EntityId each : followers)
        ExpectNear(ride.PoseOf(each).Position, Vec3d::Zero());
}

// A slowed character has its own seconds, and the platform the world's.
TEST(SplineFollower, ItCarriesASlowedRiderUpAClimbThatTilts)
{
    TrackRide ride;
    std::vector<SplineKnot> knots = kBend;
    knots[1].Position.Y = 3.0f;
    const EntityId track = ride.Track(knots, false, Transform3f::Translation(Vec3d(0, -0.25f, 0)));
    const EntityId platform = ride.Follow(track, { .AtEnd = SplineEnd::Stop, .Facing = SplineFacing::Along, .Moving = false });
    const EntityId rider = ride.Character(Vec3d(0.5f, 0.0f, 0.5f));
    ride.Entities.AddComponent<ActorTimeLeases>(rider, ActorTimeLeases{});
    ASSERT_TRUE(AcquireActorTimeLease(*ride.Entities.TryGet<ActorTimeLeases>(rider), LeaseOwner{ .Entity = rider },
                                      kActorTimeOne / 2, 0));
    ride.Run(120);
    ASSERT_TRUE(ride.Entities.HasComponent<ActorTimeDilated>(rider));
    ride.Entities.TryGet<SplineFollower>(platform)->Moving = true;
    for (int tick = 0; tick < 700; ++tick)
    {
        ride.Tick();
        ASSERT_EQ(ride.Support(rider).Surface, platform) << "tick " << tick;
    }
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
    SetSplineStops(ride.Entities, track, std::vector<SplineStop>{ { .Key = "end", .Position = Vec3d(0, 0, -10) } });
    EXPECT_TRUE(SplineFollowOperations(ride.Entities).GoToStop(kept, "end").Answer().Accepted());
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
    ride.Entities.TryGet<SplineFollower>(kept)->PutOn = 0;
    ride.Run(30);
    ExpectNear(ride.PoseOf(loaded).Position, ride.PoseOf(kept).Position);
    EXPECT_GT(ride.Of(loaded).CurrentSpeed, 1.9f);
    EXPECT_EQ(ride.Of(loaded).GoingTo.View(), "end");
}

TEST(SplineFollower, ItWaitsAtItsStopsAndIsSentToOneWhereItStays)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead, false, Transform3f::Translation(Vec3d(0, -0.25f, 0)));
    SetSplineStops(ride.Entities, track, std::vector<SplineStop>{ { .Key = "middle", .Position = Vec3d(2, 0, -5), .WaitSeconds = 1.0f },
                                                                  { .Key = "near", .Position = Vec3d(0, 0, -2) } });
    const EntityId platform = ride.Follow(track);
    const EntityId rider = ride.Character(Vec3d::Zero());
    SplineFollowOperations following(ride.Entities);
    EXPECT_EQ(following.IsAtStop(platform, "middle"), false);
    ride.Tick();
    const std::uint32_t placed = ride.TimesPlaced(platform);
    int waited = 0;
    for (int tick = 0; tick < 60 * 6; ++tick)
    {
        ride.Tick();
        waited += following.IsAtStop(platform, "middle") == true ? 1 : 0;
    }
    EXPECT_NEAR(waited, 60, 2);
    EXPECT_GT(ride.Of(platform).Distance, 5.0);
    EXPECT_EQ(ride.Support(rider).Surface, platform);

    EXPECT_TRUE(following.GoToStop(platform, "near").Answer().Accepted());
    ride.Run(60 * 8);
    EXPECT_EQ(following.IsAtStop(platform, "near"), true) << "past the one it waits at, and it stays";
    EXPECT_NEAR(*following.Distance(platform), 2.0, 1e-4);
    EXPECT_FALSE(ride.Of(platform).Moving);
    ExpectNear(ride.PoseOf(platform).Position, Vec3d(0, -0.25f, -2));
    EXPECT_EQ(ride.Support(rider).Surface, platform);
    EXPECT_EQ(ride.TimesPlaced(platform), placed) << "every metre of it was travelled";

    EXPECT_TRUE(following.Start(platform, true).Answer().Accepted());
    ride.Run(30);
    EXPECT_LT(*following.Distance(platform), 2.0);
    EXPECT_TRUE(following.Halt(platform).Answer().Accepted());
    ride.Run(60);
    const double halted = *following.Distance(platform);
    ride.Run(60);
    EXPECT_EQ(*following.Distance(platform), halted);
}

TEST(SplineFollower, WhereItCannotGoIsRefusedAndAStopTakenAwayOnTheWayHaltsIt)
{
    TrackRide ride;
    const EntityId track = ride.Track(kAhead);
    SetSplineStops(ride.Entities, track, std::vector<SplineStop>{ { .Key = "end", .Position = Vec3d(0, 0, -10) } });
    const EntityId platform = ride.Follow(track, { .Moving = false });
    SplineFollowOperations following(ride.Entities);
    const auto refused = [](VerbAnswer answer, SplineFollowRefusal reason) {
        return answer.Status == VerbAdmission::Refused && answer.Detail == static_cast<std::uint16_t>(reason);
    };
    EXPECT_TRUE(refused(following.GoToStop(platform, "attic").Answer(), SplineFollowRefusal::NoSuchStop));
    EXPECT_TRUE(refused(following.GoToStop(track, "end").Answer(), SplineFollowRefusal::NoSpline));
    EXPECT_FALSE(following.Distance(track).has_value());

    EXPECT_TRUE(following.GoToStop(platform, "end").Answer().Accepted());
    ride.Run(90);
    ride.Entities.RemoveComponent<SplineStops>(track);
    ride.Run(90);
    EXPECT_EQ(ride.Of(platform).CurrentSpeed, 0.0f);
    EXPECT_LT(ride.Of(platform).Distance, 5.0);
    SetSplineStops(ride.Entities, track, std::vector<SplineStop>{ { .Key = "end", .Position = Vec3d(0, 0, -3) } });
    ride.Run(600);
    EXPECT_NEAR(ride.Of(platform).Distance, 3.0, 1e-4) << "once it is there again, wherever it now is";
}

// A curve three times as long one way as the other, with a corner between: what is left to brake on changes at once there.
TEST(SplineFollower, OnAnUnevenlyScaledSplineItBrakesForAStopJustPastACorner)
{
    for (const double past : { 0.3, 0.4, 1.5 })
        for (const float speed : { 2.0f, 4.0f })
        {
            SCOPED_TRACE(testing::Message() << past << " m past at " << speed);
            TrackRide ride;
            const std::vector<SplineKnot> bent{ {}, { .Position = Vec3d(0, 0, -10) }, { .Position = Vec3d(10, 0, -10) } };
            const EntityId track = ride.Track(bent, true, Transform3f(Vec3d::Zero(), Quatf::Identity(), Vec3d(1, 1, 3)));
            SetSplineStops(ride.Entities, track, std::vector<SplineStop>{ { .Key = "here", .Position = Vec3d(static_cast<float>(past), 0, -10) } });
            const EntityId platform = ride.Follow(track, { .Speed = speed, .Moving = false });
            SplineFollowOperations following(ride.Entities);
            EXPECT_TRUE(following.GoToStop(platform, "here").Answer().Accepted());
            float before = 0.0f;
            for (int tick = 0; tick < 60 * 40; ++tick)
            {
                ride.Tick();
                ASSERT_LE(std::abs(ride.Of(platform).CurrentSpeed - before), 3.0f / 60.0f * 2.0f + 1e-3f) << "tick " << tick;
                before = ride.Of(platform).CurrentSpeed;
            }
            EXPECT_EQ(following.IsAtStop(platform, "here"), true);
        }
}
