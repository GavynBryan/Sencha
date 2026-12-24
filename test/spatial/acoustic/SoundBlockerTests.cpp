#include "../../support/AcousticBaking.h"

#include <ecs/World.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/SoundBlockerSystem.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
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

// Air everywhere, and in it a wall along x with `count` doorways a metre wide and two high, their middles kApart from the origin on.
AcousticZone WallWithDoorways(std::size_t count, float z = 0.0f)
{
    AcousticZone zone;
    zone.Cells.Lattice = { .Zone = Aabb3d({ -10.0f, -10.0f, -100.0f }, { 1000.0f, 10.0f, 100.0f }), .Step = 1.0f, .Levels = 10 };
    zone.Cells.Cells = { AcousticCell(AcousticCellKind::Clear, 0) };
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
        for (const BlockedRectangle& blocked : Zones.BlockedRectangles())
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
        Zones.Block(kHouse, *way, {}, {});
    }

    // The level as two zones that meet at `x`, with a dock where they do.
    void PutEitherSideOf(float x, const WalledRooms::Level& level, const Vec2d& halfDock)
    {
        const Aabb3d all = level.Bounds();
        DockEndpoint dock;
        dock.OwnerZone = kHouse;
        dock.OtherZone = kShed;
        dock.Frame = WalledRooms::DoorAcrossX({ x, 1.05f, 3.0f }, halfDock);
        Put(kShed, WalledRooms::Bake(level, Aabb3d({ x, all.Min.Y, all.Min.Z }, all.Max)).Zone);
        Zones.Put(kHouse,
                  { .Zone = WalledRooms::Bake(level, Aabb3d(all.Min, { x, all.Max.Y, all.Max.Z })).Zone,
                    .SurfaceTags = {}, .Ways = {}, .Joins = {} },
                  std::span(&dock, 1));
    }

    float LeastLossBetween(const Vec3d& listener, const Vec3d& sound) const
    {
        AcousticQuery query;
        query.StandAt(Zones, listener);
        float least = std::numeric_limits<float>::max();
        for (const AcousticArrival& heard : query.Ask(sound, {}))
            least = std::min(least, heard.Route.Loss.Decibels);
        return least;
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

TEST_F(SoundBlockerTest, WhatStandsAgainstAWorldLinkIsInNoOpening)
{
    Put(kHouse, WallWithDoorways(0));
    ApertureFrame here;
    here.HalfExtents = kHalfDoorway;
    ApertureFrame there = here;
    there.Origin.X = 50.0f;
    const AcousticLink link{ .ZoneA = kHouse, .ZoneB = kHouse, .FrameA = here, .FrameB = there };
    Zones.JoinLinks({ &link, 1 });
    ASSERT_EQ(Zones.Find(kHouse)->Joins.size(), 2u);
    Stand(Vec3d::Zero());
    Tick();
    EXPECT_TRUE(Zones.BlockedRectangles().empty()) << "who stands beside it would be taken to be at the far end";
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
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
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

TEST_F(SoundBlockerTest, ADoorwayIsBlockedByWhatCoversMostOfIt)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId curtain = Stand(Vec3d::Zero(), kHalfDoor, 5.0f, true);
    Stand({ kHalfDoorway.X + 0.05f, 0.0f, 0.2f }, { 0.1f, 1.0f, 0.1f }, 60.0f);
    Tick();
    ASSERT_EQ(Zones.BlockedRectangles().size(), 1u);
    EXPECT_EQ(Zones.BlockedRectangles()[0].Blocker, curtain) << "the crate touches it and covers none of it";

    Stand({ -0.4f, 0.0f, 0.2f }, { 0.1f, 1.0f, 0.1f }, 60.0f);
    Tick();
    EXPECT_GT(LossOf(0).Decibels, 5.0f);
    EXPECT_EQ(Zones.BlockedRectangles()[0].Blocker, curtain) << "the crate covers a quarter of it";
}

TEST_F(SoundBlockerTest, UnevenDoubleDoorsAreStillNamedByTheFirst)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId narrower = Stand({ -0.3f, 0.0f, 0.0f }, { 0.2f, 1.0f, 0.05f });
    Stand({ 0.2f, 0.0f, 0.0f }, { 0.3f, 1.0f, 0.05f });
    Tick();
    ASSERT_EQ(Zones.BlockedRectangles().size(), 1u);
    EXPECT_NEAR(LossOf(0).Decibels, 30.0f, 0.01f);
    EXPECT_EQ(Zones.BlockedRectangles()[0].Blocker, narrower);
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
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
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
    EXPECT_TRUE(Zones.BlockedRectangles().empty()) << "it stands still";
    Move(door, { 0.015f, 0.0f, 0.0f });
    Tick();
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
    Move(door, { 0.03f, 0.0f, 0.0f });
    Tick();
    EXPECT_FALSE(Zones.BlockedRectangles().empty()) << "small moves add up";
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
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
}

TEST_F(SoundBlockerTest, PastTheMostInATickTheRestAreMeasuredInTheNext)
{
    constexpr std::size_t kDoorways = kMostMeasuredATick + 8;
    Put(kHouse, WallWithDoorways(kDoorways));
    const float middle = static_cast<float>(kDoorways - 1) * kApart * 0.5f;
    const EntityId shutter = Stand({ middle, 0.0f, 0.0f }, { middle + 1.0f, 1.0f, 0.05f });
    constexpr std::size_t kAtFirst = kMostMeasuredATick / kFirstMeasureCounts;
    Tick();
    EXPECT_EQ(Zones.BlockedRectangles().size(), kAtFirst);
    EXPECT_EQ(System.Waiting(), kDoorways - kAtFirst);
    for (std::size_t measured = kAtFirst; measured < kDoorways; measured += kAtFirst)
    {
        Move(shutter, { middle, measured % 8 == 0 ? 0.0f : 0.1f, 0.0f });
        Tick();
    }
    EXPECT_EQ(Zones.BlockedRectangles().size(), kDoorways) << "one that moves every tick leaves none waiting for ever";

    while (System.Waiting() > 0)
        Tick();
    Move(shutter, { middle, 0.0f, 50.0f });
    Tick();
    EXPECT_EQ(System.Waiting(), kDoorways - kMostMeasuredATick);
    EXPECT_EQ(Zones.BlockedRectangles().size(), kDoorways - kMostMeasuredATick);
    Tick();
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
}

TEST_F(SoundBlockerTest, ADoorWhoseZoneIsWithoutPhysicsNoLongerCounts)
{
    Put(kHouse, WallWithDoorways(1));
    const EntityId door = Stand(Vec3d::Zero());
    Tick();
    ASSERT_FALSE(Zones.BlockedRectangles().empty());
    Entities.RemoveComponent<PhysicsBodyLink>(door);
    Tick();
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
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
    ASSERT_FALSE(Zones.BlockedRectangles().empty());
    TakeAway(door);
    Put(kShed, WallWithDoorways(1, 50.0f));
    Tick();
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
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

TEST_F(SoundBlockerTest, WhoStandsInADoorwayHearsWhatIsPastItsDoorThroughTheDoor)
{
    using namespace WalledRooms;
    constexpr float kThick = 1.0f;
    const Vec3d past(kRoom + kThick + 4.0f, 1.0f, 5.0f);
    Put(kHouse, Bake(TwoRooms(std::array{ kDoor }, kThick)).Zone);
    for (const float into : { 0.05f, 0.5f, 0.95f })
    {
        const float x = kRoom + into * kThick;
        const EntityId door = Stand({ x, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
        Tick();
        for (float away = 0.1f; away < 1.0f; away += 0.1f)
        {
            AcousticQuery query;
            query.StandAt(Zones, { x - away, 1.6f, 3.0f });
            for (const Vec3d& sound : { Vec3d(x + 0.2f, 1.6f, 3.0f), past })
                for (const AcousticArrival& heard : query.Ask(sound, {}))
                    EXPECT_GT(heard.Route.Loss.Decibels, 25.0f) << away << " m from a door " << into << " m in";
            for (const AcousticArrival& heard : query.Ask({ 1.0f, 1.6f, 3.0f }, {}))
                EXPECT_LT(heard.Route.Loss.Decibels, 5.0f) << "its own side of the door";
        }
        TakeAway(door);
        Tick();
    }
}

TEST_F(SoundBlockerTest, NoLineSlipsPastTheEdgeOfADoorHungOffTheWall)
{
    using namespace WalledRooms;
    Put(kHouse, Bake(TwoRooms(std::array{ kDoor })).Zone);
    Stand({ kRoom + kWall + 0.4f, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
    Tick();
    AcousticQuery query;
    query.StandAt(Zones, { kRoom - 1.0f, 1.0f, 1.7f });
    const std::span<const AcousticArrival> heard = query.Ask({ kRoom + 1.2f, 1.0f, 4.35f }, {});
    ASSERT_TRUE(query.Solids().empty()) << "the line goes through the doorway";
    EXPECT_NEAR(heard.front().Route.Loss.Decibels, 30.0f, 0.5f);
}

TEST_F(SoundBlockerTest, NoLineSlipsPastADoorHungOffTheWallWhereTwoZonesMeet)
{
    using namespace WalledRooms;
    PutEitherSideOf(kRoom + kWall * 0.5f, TwoRooms(std::array{ kDoor }), { 0.5f, 1.05f });
    Stand({ kRoom + kWall + 0.4f, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
    Tick();
    EXPECT_NEAR(LeastLossBetween({ kRoom - 1.0f, 1.0f, 1.7f }, { kRoom + 1.2f, 1.0f, 4.35f }), 30.0f, 0.5f);
}

TEST_F(SoundBlockerTest, BetweenACurtainAndAShutDoorTheDoorStillMuffles)
{
    using namespace WalledRooms;
    constexpr float kLeft = 0.75f;
    const auto expectMuffled = [&](float curtain, float door, float halfDoor, const char* where)
    {
        const EntityId hung = Stand({ curtain, 1.05f, 3.0f }, { 0.02f, 1.05f, 0.5f }, 3.0f);
        const EntityId shut = Stand({ door, 1.05f, 3.0f }, { halfDoor, 1.05f, 0.5f }, 30.0f);
        Tick();
        const Vec3d between(std::lerp(curtain, door - halfDoor, kLeft), 1.6f, 3.0f);
        EXPECT_NEAR(LeastLossBetween(between, { door + 4.0f, 1.6f, 3.0f }), 30.0f, 0.5f) << where;
        TakeAway(hung);
        TakeAway(shut);
        Tick();
    };
    Put(kHouse, Bake(TwoRooms(std::array{ kDoor }, 1.0f)).Zone);
    expectMuffled(kRoom + 0.5f, kRoom + 0.95f, 0.05f, "at the far face of a metre of wall");

    Put(kHouse, Bake(TwoRooms(std::array{ kDoor }, 0.2f)).Zone);
    expectMuffled(kRoom + 0.1f, kRoom + 0.55f, 0.05f, "hung off the wall");

    const std::array placed{ DoorAcrossX({ kRoom + 1.5f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    Put(kHouse, BakeParted(TwoRooms(std::array{ kDoor }, 4.0f), placed).Zone);
    expectMuffled(kRoom + 1.5f, kRoom + 1.9f, 0.05f, "slid from where it was placed in a passage");

    PutEitherSideOf(kRoom + 0.5f, TwoRooms(std::array{ kDoor }, 1.0f), { 0.5f, 1.05f });
    expectMuffled(kRoom + 0.5f, kRoom + 0.95f, 0.05f, "where two zones meet");
}

TEST_F(SoundBlockerTest, ADoorDeepInAThickWallMufflesWhatIsPastIt)
{
    using namespace WalledRooms;
    constexpr float kThick = 4.0f;
    const Vec3d middle(kRoom + 1.5f, 1.05f, 3.0f);
    const std::array parting{ DoorAcrossX(middle, { 0.5f, 1.05f }) };
    Put(kHouse, BakeParted(TwoRooms(std::array{ kDoor }, kThick), parting).Zone);
    const auto lossAt = [&](float x)
    {
        AcousticQuery query;
        query.StandAt(Zones, { 1.0f, 1.0f, 3.0f });
        return query.Ask({ x, 1.0f, 3.0f }, {}).front().Route.Loss.Decibels;
    };
    Stand(middle, { 0.05f, 1.05f, 0.5f });
    Tick();
    EXPECT_NEAR(lossAt(middle.X - 0.5f), 0.0f, 0.01f);
    EXPECT_NEAR(lossAt(middle.X + 0.5f), 30.0f, 0.01f);
    EXPECT_NEAR(lossAt(kRoom + kThick + 4.0f), 30.0f, 0.01f);
}

TEST_F(SoundBlockerTest, WhoStandsUpToADoorPastTheMiddleOfADockHearsThroughIt)
{
    using namespace WalledRooms;
    constexpr float kThick = 1.0f;
    PutEitherSideOf(kRoom + kThick * 0.5f, TwoRooms(std::array{ kDoor }, kThick), { 0.5f, 1.05f });
    const float door = kRoom + kThick - 0.05f;
    Stand({ door, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
    Tick();
    EXPECT_NEAR(LeastLossBetween({ door - 0.25f, 1.6f, 3.0f }, { kRoom + kThick + 4.0f, 1.6f, 3.0f }), 30.0f, 0.5f);
}

TEST_F(SoundBlockerTest, ADoorThatSlidAlongItsPassageStillPartsWhoStandsByIt)
{
    using namespace WalledRooms;
    constexpr float kThick = 4.0f;
    const Vec3d placed(kRoom + 1.5f, 1.05f, 3.0f);
    Put(kHouse, BakeParted(TwoRooms(std::array{ kDoor }, kThick), std::array{ DoorAcrossX(placed, { 0.5f, 1.05f }) }).Zone);
    for (const float slid : { -0.4f, 0.0f, 0.4f })
    {
        const float x = placed.X + slid;
        const EntityId door = Stand({ x, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
        Tick();
        EXPECT_NEAR(LeastLossBetween({ x - 0.2f, 1.6f, 3.0f }, { kRoom + kThick + 4.0f, 1.6f, 3.0f }), 30.0f, 0.5f) << slid;
        EXPECT_NEAR(LeastLossBetween({ x + 0.2f, 1.6f, 3.0f }, { 1.0f, 1.6f, 3.0f }), 30.0f, 0.5f) << slid;
        TakeAway(door);
        Tick();
    }
}

TEST_F(SoundBlockerTest, BetweenTwoShutDoorsCloseTogetherBothRoomsAreMuffled)
{
    using namespace WalledRooms;
    constexpr float kThick = 0.6f;
    const std::array leaves{ DoorAcrossX({ kRoom + 0.05f, 1.05f, 3.0f }, { 0.5f, 1.05f }),
                             DoorAcrossX({ kRoom + kThick - 0.05f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    Put(kHouse, BakeParted(TwoRooms(std::array{ kDoor }, kThick), leaves).Zone);
    Stand(leaves[0].Origin, { 0.05f, 1.05f, 0.5f }, 30.0f);
    Stand(leaves[1].Origin, { 0.05f, 1.05f, 0.5f }, 40.0f);
    Tick();
    const Vec3d between(kRoom + kThick * 0.5f, 1.6f, 3.0f);
    EXPECT_GT(LeastLossBetween(between, { 2.0f, 1.6f, 3.0f }), 29.0f);
    EXPECT_GT(LeastLossBetween(between, { kRoom + 4.0f, 1.6f, 3.0f }), 29.0f);
}

TEST_F(SoundBlockerTest, ADoorWhereTwoZonesMeetShutsADockWiderThanItsDoorway)
{
    using namespace WalledRooms;
    const Level rooms = TwoRooms(std::array{ kDoor });
    constexpr float kMiddle = kRoom + kWall * 0.5f;
    PutEitherSideOf(kMiddle, rooms, { 0.7f, 1.05f });
    ASSERT_GT(Zones.Find(kHouse)->Joins.front().Frame.HalfExtents.X, 0.6f) << "it holds some of the wall";

    Stand({ kMiddle, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
    Tick();
    ASSERT_FALSE(Zones.BlockedRectangles().empty());
    for (const BlockedRectangle& blocked : Zones.BlockedRectangles())
        EXPECT_NEAR(blocked.Loss.Decibels, 30.0f, 0.01f);
}

TEST_F(SoundBlockerTest, ADoorWhereTwoZonesOverlapCountsOnce)
{
    using namespace WalledRooms;
    const Level rooms = TwoRooms(std::array{ kDoor });
    const Aabb3d all = rooms.Bounds();
    constexpr float kMiddle = kRoom + kWall * 0.5f;
    constexpr float kPast = 1.0f;
    Put(kHouse, Bake(rooms, Aabb3d(all.Min, { kMiddle + kPast, all.Max.Y, all.Max.Z })).Zone);
    Put(kShed, Bake(rooms, Aabb3d({ kMiddle - kPast, all.Min.Y, all.Min.Z }, all.Max)).Zone);
    Stand({ kMiddle, 1.05f, 3.0f }, { 0.05f, 1.05f, 0.5f });
    Tick();
    ASSERT_EQ(Zones.BlockedRectangles().size(), 2u) << "each zone has the doorway";
    AcousticQuery query;
    query.StandAt(Zones, { 1.0f, 1.0f, 3.0f });
    const auto heard = query.Ask({ 11.0f, 1.0f, 3.0f }, {});
    ASSERT_EQ(heard.size(), 1u);
    EXPECT_NEAR(heard[0].Route.Loss.Decibels, 30.0f, 0.01f);
}
