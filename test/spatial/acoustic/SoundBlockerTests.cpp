#include "../../support/AcousticBaking.h"

#include <ecs/World.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/SoundBlockerSystem.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace
{
constexpr ZoneId kHouse{ 7 };
constexpr ZoneId kShed{ 8 };
constexpr float kWallDepth = 0.2f;
constexpr Vec2d kHalfDoorway{ 0.5f, 1.0f };
constexpr Vec3d kHalfDoor{ 0.5f, 1.0f, 0.05f };
constexpr float kApart = 3.0f;

// A wall along x with `count` doorways a metre wide and two high, their middles kApart from the origin on.
AcousticZone WallWithDoorways(std::size_t count, float z = 0.0f)
{
    AcousticZone zone;
    zone.Nodes.resize(2);
    for (std::size_t i = 0; i < count; ++i)
    {
        AcousticOpening& opening = zone.Openings.emplace_back();
        opening.NodeA = 0;
        opening.NodeB = 1;
        opening.Frame.Origin = Vec3d(static_cast<float>(i) * kApart, 0.0f, z);
        opening.Frame.HalfExtents = kHalfDoorway;
        opening.Area = 2.0f;
        opening.Depth = kWallDepth;
    }
    return zone;
}

class SoundBlockerTest : public ::testing::Test
{
protected:
    SoundBlockerTest()
        : Zones(Entities.AddResource<AcousticZones>())
    {
        Entities.RegisterComponent<SoundBlocker>();
        Entities.RegisterComponent<PhysicsBodyLink>();
    }

    void Put(ZoneId id, AcousticZone zone)
    {
        Zones.Put(id, { .Zone = std::move(zone), .SurfaceTags = {}, .Ways = {}, .Joins = {} }, {});
    }

    EntityId Stand(const Vec3d& position, const Vec3d& halfExtents = kHalfDoor, float decibels = 30.0f,
                   bool isTrigger = false)
    {
        const EntityId entity = Entities.CreateEntity();
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(halfExtents);
        body.Position = position;
        body.Motion = BodyMotion::Kinematic;
        body.Layer = isTrigger ? CollisionLayer::Trigger : CollisionLayer::Moving;
        body.IsTrigger = isTrigger;
        body.UserData = PackEntity(entity);
        Entities.AddComponent<PhysicsBodyLink>(entity, { .Body = Bodies.AddBody(body) });
        Entities.AddComponent<SoundBlocker>(entity, { .Decibels = decibels });
        return entity;
    }

    void Move(EntityId blocker, const Vec3d& position, float turnedDegrees = 0.0f)
    {
        Bodies.SetBodyTransform(std::as_const(Entities).TryGet<PhysicsBodyLink>(blocker)->Body, position,
                                Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(turnedDegrees)));
    }

    void TakeAway(EntityId blocker)
    {
        Bodies.RemoveBody(std::as_const(Entities).TryGet<PhysicsBodyLink>(blocker)->Body);
        Entities.DestroyEntity(blocker);
    }

    void Tick() { System.Update(Entities); }

    AcousticLoss LossOf(std::size_t doorway, ZoneId zone = kHouse) const
    {
        const Vec3d middle(static_cast<float>(doorway) * kApart, 0.0f, 0.0f);
        for (const BlockedRectangle& blocked : Zones.Blocked())
            if (blocked.Zone == zone && std::abs(blocked.Frame.Origin.X - middle.X) < 0.1f)
                return blocked.Loss;
        return {};
    }

    // So that a second measurement shows.
    void SayNothingStandsIn(std::size_t doorway)
    {
        const AcousticWays& ways = Zones.Find(kHouse)->Ways;
        const auto way = std::ranges::find(ways, static_cast<std::uint32_t>(doorway), &AcousticWay::Opening);
        ASSERT_NE(way, ways.end());
        Zones.Block(kHouse, *way, {});
    }

    World Entities;
    AcousticZones& Zones;
    PhysicsWorld Bodies;
    SoundBlockerSystem System{ Bodies };
};
} // namespace

TEST_F(SoundBlockerTest, AShutDoorStopsWhatItSaysItDoes)
{
    Put(kHouse, WallWithDoorways(2));
    Stand(Vec3d::Zero());
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
    EXPECT_NEAR(LossOf(0).HighDecibels, 45.0f, 0.01f);
    EXPECT_EQ(LossOf(1), AcousticLoss{});
}

TEST_F(SoundBlockerTest, ADoorAjarLetsMostOfItsLossGo)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    Move(door, { 0.125f, 0.0f, 0.0f });
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 9.0f, 0.1f) << "an eighth is open";
    Move(door, { 0.5f, 0.0f, 0.0f });
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 3.0f, 0.1f) << "half is open";
    Move(door, { 1.2f, 0.0f, 0.0f });
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty());
}

TEST_F(SoundBlockerTest, ADoorSwungOpenLetsSoundBy)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    Move(door, { -0.5f, 0.0f, 0.5f }, 90.0f);
    Tick();
    EXPECT_LT(LossOf(0).Decibels, 1.0f);
}

TEST_F(SoundBlockerTest, TurningInPlaceIsMoving)
{
    Put(kHouse, WallWithDoorways(1));
    const Vec3d halfLeaf(0.5f, 1.0f, 0.02f);
    const EntityId leaf = Stand(Vec3d::Zero(), halfLeaf);
    Move(leaf, Vec3d::Zero(), 45.0f);
    Tick();
    const AcousticLoss turned = LossOf(0);
    ASSERT_GT(turned.Decibels, 1.0f);
    SayNothingStandsIn(0);
    Move(leaf, Vec3d::Zero(), -45.0f);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, turned.Decibels, 0.01f) << "its bounds are the same";
}

TEST_F(SoundBlockerTest, TwoLeavesShutOneDoorway)
{
    Put(kHouse, WallWithDoorways(1));
    const Vec3d halfLeaf(0.25f, 1.0f, 0.05f);
    Stand({ -0.25f, 0.0f, 0.0f }, halfLeaf);
    const EntityId right = Stand({ 0.25f, 0.0f, 0.0f }, halfLeaf);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
    TakeAway(right);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 3.0f, 0.1f);
}

TEST_F(SoundBlockerTest, OfTwoOneBehindTheOtherTheStrongerCounts)
{
    Put(kHouse, WallWithDoorways(1));
    Stand({ 0.0f, 0.0f, -0.2f }, kHalfDoor, 5.0f);
    Stand({ 0.0f, 0.0f, 0.2f }, kHalfDoor, 40.0f);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 40.0f, 0.01f);
}

TEST_F(SoundBlockerTest, ACurtainPeopleWalkThroughStopsSound)
{
    Put(kHouse, WallWithDoorways(1));
    Stand(Vec3d::Zero(), kHalfDoor, 5.0f, true);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 5.0f, 0.01f);
}

TEST_F(SoundBlockerTest, OnlyThePartOfTheRectangleThatIsOpenCounts)
{
    AcousticZone zone = WallWithDoorways(1);
    std::vector<Triangle3d> post;
    AppendBox(post, { -0.5f, -1.0f, -0.1f }, { 0.0f, 1.0f, 0.1f }, true);
    zone.Surfaces.Build(std::move(post));
    Put(kHouse, std::move(zone));
    Stand({ 0.25f, 0.0f, 0.0f }, { 0.25f, 1.0f, 0.05f });
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
}

TEST_F(SoundBlockerTest, ADoorOnEitherFaceOfTheWallShutsTheDoorway)
{
    Put(kHouse, WallWithDoorways(2));
    Stand({ 0.0f, 0.0f, -0.4f });
    Stand({ kApart, 0.0f, 0.4f });
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
    EXPECT_NEAR(LossOf(1).Decibels, 30.0f, 0.01f);
}

TEST_F(SoundBlockerTest, WhatStandsInTheOpenBlocksNothing)
{
    Put(kHouse, WallWithDoorways(1));
    Stand({ 0.0f, 0.0f, 2.0f });
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty());
}

TEST_F(SoundBlockerTest, SaysNoMoreThanMakesSense)
{
    Put(kHouse, WallWithDoorways(3));
    Stand({ 0.0f, 0.0f, 0.0f }, kHalfDoor, -10.0f);
    Stand({ kApart, 0.0f, 0.0f }, kHalfDoor, 1.0e9f);
    Stand({ kApart * 2.0f, 0.0f, 0.0f }, kHalfDoor, std::numeric_limits<float>::quiet_NaN());
    Tick();
    EXPECT_EQ(LossOf(0), AcousticLoss{});
    EXPECT_NEAR(LossOf(1).Decibels, kMostBlocked, 0.01f);
    EXPECT_NEAR(LossOf(1).HighDecibels, kMostBlocked, 0.01f);
    EXPECT_EQ(LossOf(2), AcousticLoss{});
}

TEST_F(SoundBlockerTest, NothingMakesADoorwayLouder)
{
    Put(kHouse, WallWithDoorways(1));
    const Vec3d halfLeaf(0.25f, 1.0f, 0.05f);
    Stand({ -0.25f, 0.0f, 0.0f }, halfLeaf);
    Stand({ 0.25f, 0.0f, 0.0f }, halfLeaf, -20.0f);
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 3.0f, 0.1f) << "as if the second were not there";
}

TEST_F(SoundBlockerTest, IsMeasuredAgainOnlyOnceItHasMovedFarEnough)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    SayNothingStandsIn(0);
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty()) << "it stands still";
    Move(door, { 0.015f, 0.0f, 0.0f });
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty());
    Move(door, { 0.03f, 0.0f, 0.0f });
    Tick();
    EXPECT_FALSE(Zones.Blocked().empty()) << "small moves add up";
}

TEST_F(SoundBlockerTest, WhatItStopsMayChangeWhileItStands)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    Entities.TryGet<SoundBlocker>(door)->Decibels = 50.0f;
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 50.0f, 0.01f);
    Entities.RemoveComponent<SoundBlocker>(door);
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty());
}

TEST_F(SoundBlockerTest, PastTheMostInATickTheRestAreMeasuredInTheNext)
{
    constexpr std::size_t kDoorways = kMostMeasuredATick + 8;
    Put(kHouse, WallWithDoorways(kDoorways));
    const float middle = static_cast<float>(kDoorways - 1) * kApart * 0.5f;
    const EntityId shutter = Stand({ middle, 0.0f, 0.0f }, { middle + 1.0f, 1.0f, 0.05f });
    Tick();
    EXPECT_EQ(Zones.Blocked().size(), kMostMeasuredATick);
    EXPECT_EQ(System.Waiting(), kDoorways - kMostMeasuredATick);
    Move(shutter, { middle, 0.1f, 0.0f });
    Tick();
    EXPECT_EQ(Zones.Blocked().size(), kDoorways) << "one that moves every tick leaves none waiting for ever";
}

TEST_F(SoundBlockerTest, AZoneThatComesFindsWhatStandsInItsDoorways)
{
    Stand(Vec3d::Zero());
    Tick();
    Put(kHouse, WallWithDoorways(1));
    Tick();
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
}

TEST_F(SoundBlockerTest, ADoorThatGoesAsAZoneComesLeavesItsDoorwayOpen)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    ASSERT_FALSE(Zones.Blocked().empty());
    TakeAway(door);
    Put(kShed, WallWithDoorways(1, 50.0f));
    Tick();
    EXPECT_TRUE(Zones.Blocked().empty());
}

TEST_F(SoundBlockerTest, ADoorInACookedDoorwayMufflesWhatIsPastIt)
{
    using namespace WalledRooms;
    Put(kHouse, Bake(TwoRooms(std::array{ kDoor })).Zone);
    const Vec3d ear(1.0f, 1.0f, 3.0f);
    const Vec3d sound(11.0f, 1.0f, 3.0f);
    AcousticQuery query;
    query.StandAt(Zones, ear);
    ASSERT_EQ(query.Ask(sound, {})[0].Kind, AcousticArrivalKind::Direct);

    Stand({ kRoom + kWall * 0.5f, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f }, 25.0f);
    Tick();
    const auto heard = query.Ask(sound, {});
    ASSERT_EQ(heard.size(), 1u);
    EXPECT_EQ(heard[0].Kind, AcousticArrivalKind::Through);
    EXPECT_NEAR(heard[0].Route.Loss.Decibels, 25.0f, 2.0f);
}
