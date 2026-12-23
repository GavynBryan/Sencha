#include "../support/AcousticBaking.h"

#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

using namespace WalledRooms;

namespace
{
constexpr ZoneId kWest{ 11 };
constexpr ZoneId kEast{ 12 };
constexpr float kEar = 1.6f;
constexpr Hole kWholeWall{ 0.0f, kRoom, 0.0f, kHeight };

LoadedAcousticZone Loaded(AcousticZone zone)
{
    return { .Zone = std::move(zone), .SurfaceTags = {}, .Ways = {}, .Joins = {} };
}

DockEndpoint DockAcrossX(ZoneId from, ZoneId to, float x, const Hole& hole)
{
    DockEndpoint dock;
    dock.Id = DockId{ 5 };
    dock.OwnerZone = from;
    dock.OtherZone = to;
    dock.Frame.Origin = Vec3d(x, (hole.YMin + hole.YMax) * 0.5f, (hole.ZMin + hole.ZMax) * 0.5f);
    dock.Frame.Normal = Vec3d(from == kWest ? 1.0f : -1.0f, 0.0f, 0.0f);
    dock.Frame.Up = Vec3d::Up();
    dock.Frame.Right = dock.Frame.Up.Cross(dock.Frame.Normal);
    dock.Frame.HalfExtents = Vec2d((hole.ZMax - hole.ZMin) * 0.5f, (hole.YMax - hole.YMin) * 0.5f);
    return dock;
}

// Something heard whole within a metre, and half as loud at each doubling after.
float FallingOff(float metres)
{
    return 1.0f / std::max(metres, 1.0f);
}

std::vector<AcousticArrival> OfKind(std::span<const AcousticArrival> arrivals, AcousticArrivalKind kind)
{
    std::vector<AcousticArrival> found;
    std::ranges::copy_if(arrivals, std::back_inserter(found),
                         [kind](const AcousticArrival& arrival) { return arrival.Kind == kind; });
    return found;
}

// One hall as long as two rooms, with a shed across the middle of it that sound can go beside and over.
const Aabb3d kShed({ 4.0f, 0.0f, 2.0f }, { 8.0f, 2.0f, 4.0f });
Level HallWithAShed()
{
    Level level;
    AddShell(level, { kRoom * 2.0f + kWall, kHeight, kRoom });
    level.AddSolid(kShed.Min, kShed.Max);
    return level;
}

// Three rooms in a row, the doorways between them at opposite sides.
Level ThreeRooms()
{
    constexpr Hole kFirst{ 4.5f, 5.5f, 0.0f, 2.1f };
    constexpr Hole kSecond{ 0.5f, 1.5f, 0.0f, 2.1f };
    Level level;
    AddShell(level, { kPitch * 3.0f - kWall, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, kWall, std::array{ kFirst });
    AddWallWithHoles(level, kPitch + kRoom, kWall, std::array{ kSecond });
    return level;
}

// Another entity for each rectangle.
EntityId DoorIn(const AcousticWay& way)
{
    return { way.Rectangle, 1 };
}

class AcousticQueryTest : public ::testing::Test
{
protected:
    void PutWhole(const Level& level) { Zones.Put(kWest, Loaded(Bake(level).Zone), {}); }

    std::span<const AcousticArrival> Between(const Vec3d& here, const Vec3d& there)
    {
        Query.StandAt(Zones, here);
        return Query.Ask(there, {});
    }

    // Decibels of all of it together.
    float Loudness(const Vec3d& here, const Vec3d& there)
    {
        return 20.0f * std::log10(MixArrivals(Between(here, there), here, FallingOff).Gain);
    }

    // The two rooms cooked as two zones that meet in the middle of the wall between them.
    void PutHalves(const Level& level, std::span<const Hole> docks, bool eastFirst = false)
    {
        const Aabb3d all = level.Bounds();
        const float middle = kRoom + kWall * 0.5f;
        std::vector<DockEndpoint> toEast;
        std::vector<DockEndpoint> toWest;
        for (const Hole& dock : docks)
        {
            toEast.push_back(DockAcrossX(kWest, kEast, middle, dock));
            toWest.push_back(DockAcrossX(kEast, kWest, middle, dock));
        }
        const auto putWest = [&]
        { Zones.Put(kWest, Loaded(Bake(level, Aabb3d(all.Min, { middle, all.Max.Y, all.Max.Z })).Zone), toEast); };
        const auto putEast = [&]
        { Zones.Put(kEast, Loaded(Bake(level, Aabb3d({ middle, all.Min.Y, all.Min.Z }, all.Max)).Zone), toWest); };
        if (eastFirst)
            putEast();
        putWest();
        if (!eastFirst)
            putEast();
    }

    // Blocks the zone's openings whose middle is within half a metre of `z`, as a door in them would.
    void Shut(ZoneId zone, float z, const AcousticLoss& loss)
    {
        const LoadedAcousticZone& loaded = *Zones.Find(zone);
        for (const AcousticWays* ways : { &loaded.Ways, &loaded.Joins })
            for (const AcousticWay& way : *ways)
                if (std::abs(way.Frame.Origin.Z - z) < 0.5f)
                    Zones.Block(zone, way, loss, DoorIn(way));
    }

    AcousticZones Zones;
    AcousticQuery Query;
};
} // namespace

TEST_F(AcousticQueryTest, AClearLineIsHeardDirectlyAndWhole)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const auto heard = Between({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f });
    ASSERT_EQ(heard.size(), 1u);
    EXPECT_EQ(heard[0].Kind, AcousticArrivalKind::Direct);
    EXPECT_FLOAT_EQ(heard[0].Route.Metres, 10.0f);
    EXPECT_EQ(heard[0].Route.Loss.Decibels, 0.0f);
}

TEST_F(AcousticQueryTest, WithNoWayRoundOnlyWhatComesThroughTheWallIsHeard)
{
    PutWhole(TwoRooms({}));
    const auto heard = Between({ 3.0f, kEar, 3.0f }, { 9.0f, kEar, 3.0f });
    ASSERT_EQ(heard.size(), 1u);
    EXPECT_EQ(heard[0].Kind, AcousticArrivalKind::Through);
    const AcousticMaterial wall;
    EXPECT_NEAR(heard[0].Route.Loss.Decibels, wall.DecibelsPerSolid + wall.DecibelsPerMetre * kWall, 0.01f);
    EXPECT_GT(heard[0].Route.Loss.HighDecibels, heard[0].Route.Loss.Decibels);
    ASSERT_EQ(Query.Solids().size(), 1u);
    EXPECT_NEAR(Query.Solids()[0].Enter, kRoom - 3.0f, 0.001f);
    EXPECT_NEAR(Query.Solids()[0].Leave, kRoom + kWall - 3.0f, 0.001f);
}

TEST_F(AcousticQueryTest, ASoundPastADoorwayIsHeardFromTheDoorway)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d here(3.0f, kEar, 5.5f);
    const Vec3d there(9.0f, kEar, 5.5f);
    const std::vector<AcousticArrival> around = OfKind(Between(here, there), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u);
    const AcousticRoute& route = around[0].Route;
    EXPECT_NEAR(route.FirstPoint.X, kRoom + kWall * 0.5f, kWall);
    EXPECT_NEAR(route.FirstPoint.Z, kDoor.ZMax, 0.3f);
    const float shortest = 2.0f * std::hypot(3.0f, 2.0f);
    EXPECT_NEAR(route.Metres, shortest, 0.6f);
    EXPECT_GT(route.Loss.Decibels, 0.0f);
    EXPECT_GT(route.Loss.HighDecibels, route.Loss.Decibels);
}

TEST_F(AcousticQueryTest, TwoDoorwaysAreHeardApart)
{
    constexpr Hole kNear{ 0.5f, 1.5f, 0.0f, 2.1f };
    constexpr Hole kFar{ 4.5f, 5.5f, 0.0f, 2.1f };
    PutWhole(TwoRooms(std::array{ kNear, kFar }));
    const std::vector<AcousticArrival> around =
        OfKind(Between({ 4.0f, kEar, 3.0f }, { 8.5f, kEar, 3.0f }), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 2u);
    const auto [low, high] = std::minmax(around[0].Route.FirstPoint.Z, around[1].Route.FirstPoint.Z);
    EXPECT_LT(low, 1.6f);
    EXPECT_GT(high, 4.4f);
}

TEST_F(AcousticQueryTest, OnlyTheThreeShortestWaysRoundAreHeard)
{
    constexpr std::array kFour{ Hole{ 0.2f, 0.9f, 0.0f, 2.1f }, Hole{ 1.5f, 2.2f, 0.0f, 2.1f },
                                Hole{ 3.8f, 4.5f, 0.0f, 2.1f }, Hole{ 5.1f, 5.8f, 0.0f, 2.1f } };
    PutWhole(TwoRooms(kFour));
    ASSERT_EQ(Zones.Find(kWest)->Zone.Openings.size(), kFour.size());
    const std::vector<AcousticArrival> around =
        OfKind(Between({ 5.0f, kEar, 2.8f }, { 7.2f, kEar, 2.8f }), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), AcousticWalk::kMostRoutes);
    for (const AcousticArrival& arrival : around)
        EXPECT_LT(arrival.Route.FirstPoint.Z, 5.0f) << "the farthest doorway is the one left out";
}

TEST_F(AcousticQueryTest, EitherEndMayAsk)
{
    PutWhole(ThreeRooms());
    const Vec3d here(1.0f, kEar, 1.0f);
    const Vec3d there(kPitch * 2.0f + 5.0f, kEar, 5.0f);
    const float one = Loudness(here, there);
    const float other = Loudness(there, here);
    EXPECT_NEAR(one, other, 1.5f);
}

TEST_F(AcousticQueryTest, TheTurnsOfARouteAccountForAllItLoses)
{
    PutWhole(ThreeRooms());
    const std::vector<AcousticArrival> around =
        OfKind(Between({ 1.0f, kEar, 1.0f }, { kPitch * 2.0f + 5.0f, kEar, 5.0f }), AcousticArrivalKind::Around);
    ASSERT_FALSE(around.empty());
    const std::span<const AcousticTurn> turns = Query.Walked().TurnsOf(around[0].Route);
    ASSERT_GE(turns.size(), 2u);
    EXPECT_EQ(turns.front().Position, around[0].Route.FirstPoint);
    EXPECT_EQ(turns.back().Position, around[0].Route.LastPoint);
    AcousticLoss total;
    for (const AcousticTurn& turn : turns)
        total = total + turn.Loss;
    EXPECT_NEAR(total.Decibels, around[0].Route.Loss.Decibels, 0.01f);
    EXPECT_NEAR(total.HighDecibels, around[0].Route.Loss.HighDecibels, 0.01f);
}

TEST_F(AcousticQueryTest, WalkingPastADoorwayNeverJumps)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d sound(9.5f, kEar, 1.0f);
    float before = Loudness({ 4.0f, kEar, 0.3f }, sound);
    for (int step = 1; step <= 270; ++step)
    {
        const float z = 0.3f + 0.02f * static_cast<float>(step);
        const float heard = Loudness({ 4.0f, kEar, z }, sound);
        EXPECT_NEAR(heard, before, 0.5f) << "at z " << z;
        before = heard;
    }
}

TEST_F(AcousticQueryTest, WalkingThroughADoorwayNeverJumps)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d sound(10.0f, kEar, 0.5f);
    float before = Loudness({ 5.0f, kEar, 3.3f }, sound);
    for (int step = 1; step <= 125; ++step)
    {
        const float x = 5.0f + 0.02f * static_cast<float>(step);
        const float heard = Loudness({ x, kEar, 3.3f }, sound);
        EXPECT_NEAR(heard, before, 0.5f) << "at x " << x;
        before = heard;
    }
}

TEST_F(AcousticQueryTest, WhatIsInTheWayNeverMakesASoundLouder)
{
    PutWhole(TwoRooms(std::array{ kDoor, kWindow }));
    const Vec3d here(5.4f, kEar, 5.2f);
    const Vec3d sound(9.5f, kEar, 1.0f);
    ASSERT_GE(OfKind(Between(here, sound), AcousticArrivalKind::Around).size(), 2u);
    EXPECT_LE(Loudness(here, sound), 20.0f * std::log10(FallingOff(Vec3d::Distance(here, sound))) + 0.001f);
}

TEST_F(AcousticQueryTest, SomethingJustInsideAWallIsHeardFromTheNearestAir)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d sound(9.0f, kEar, 5.5f);
    const Vec3d inWall(3.0f, kEar, kRoom + kWall * 0.5f);
    EXPECT_EQ(OfKind(Between(sound, inWall), AcousticArrivalKind::Around).size(), 1u);
    EXPECT_EQ(OfKind(Between(inWall, sound), AcousticArrivalKind::Around).size(), 1u);
}

TEST_F(AcousticQueryTest, BehindAPillarIsDullerTheThickerItIs)
{
    const auto behind = [this](float thickness)
    {
        Level level;
        AddShell(level, { 10.0f, kHeight, 10.0f });
        level.AddSolid({ 5.0f, 0.0f, 4.7f }, { 5.0f + thickness, kHeight, 5.3f });
        PutWhole(level);
        const std::vector<AcousticArrival> around =
            OfKind(Between({ 2.0f, kEar, 5.0f }, { 8.0f, kEar, 5.0f }), AcousticArrivalKind::Around);
        EXPECT_EQ(around.size(), 1u);
        return around.empty() ? AcousticLoss{} : around[0].Route.Loss;
    };
    const AcousticLoss thin = behind(0.1f);
    const AcousticLoss thick = behind(0.8f);
    EXPECT_GT(thin.Decibels, 0.0f);
    EXPECT_GT(thick.Decibels, thin.Decibels);
    EXPECT_GT(thick.HighDecibels, thick.Decibels);
}

TEST_F(AcousticQueryTest, TwoZonesThatMeetAtADoorwaySoundLikeOne)
{
    const Level level = TwoRooms(std::array{ kDoor });
    const Vec3d here(3.0f, kEar, 5.5f);
    const Vec3d there(9.0f, kEar, 5.5f);
    PutWhole(level);
    const float whole = Loudness(here, there);
    PutHalves(level, std::array{ kDoor });
    EXPECT_EQ(OfKind(Between(here, there), AcousticArrivalKind::Around).size(), 1u);
    EXPECT_NEAR(Loudness(here, there), whole, 1.0f);
}

TEST_F(AcousticQueryTest, AZoneThatGoesTakesTheWayRoundWithIt)
{
    PutHalves(TwoRooms(std::array{ kDoor }), std::array{ kDoor });
    const Vec3d here(3.0f, kEar, 5.5f);
    const Vec3d there(9.0f, kEar, 5.5f);
    ASSERT_EQ(OfKind(Between(here, there), AcousticArrivalKind::Around).size(), 1u);
    Zones.Remove(kEast);
    EXPECT_TRUE(Zones.Find(kWest)->Joins.empty());
    EXPECT_TRUE(OfKind(Between(here, there), AcousticArrivalKind::Around).empty());
}

TEST_F(AcousticQueryTest, ADockOverAWallJoinsOnlyWhereItIsOpen)
{
    PutHalves(TwoRooms(std::array{ kDoor, kWindow }), std::array{ kWholeWall });
    const AcousticWays& joins = Zones.Find(kWest)->Joins;
    ASSERT_EQ(joins.size(), 2u);
    for (const AcousticWay& join : joins)
        EXPECT_LT(join.Area, 3.0f);
    EXPECT_EQ(Zones.Find(kEast)->Joins.size(), 2u);
}

TEST_F(AcousticQueryTest, AJoinCoversNothingSolid)
{
    PutHalves(HallWithAShed(), std::array{ kWholeWall });
    const AcousticWays& joins = Zones.Find(kWest)->Joins;
    ASSERT_GE(joins.size(), 3u) << "beside the shed on both sides, and over it";
    float covered = 0.0f;
    for (const AcousticWay& join : joins)
    {
        EXPECT_EQ(join.Opening, joins[0].Opening);
        covered += join.Frame.HalfExtents.X * join.Frame.HalfExtents.Y * 4.0f;
        const bool overShed = std::abs(join.Frame.Origin.Z - 3.0f) < 0.9f + join.Frame.HalfExtents.X;
        const float bottom = join.Frame.Origin.Y - join.Frame.HalfExtents.Y;
        EXPECT_TRUE(!overShed || bottom >= kShed.Max.Y - 0.01f) << join.Frame.Origin.Z << " from " << bottom;
    }
    EXPECT_NEAR(covered, joins[0].Area, 0.01f);
}

TEST_F(AcousticQueryTest, AShedAcrossADockDullsWhatIsBehindIt)
{
    const Vec3d here(2.0f, 1.0f, 3.0f);
    const Vec3d there(10.0f, 1.0f, 3.0f);
    PutWhole(HallWithAShed());
    const float whole = Loudness(here, there);
    PutHalves(HallWithAShed(), std::array{ kWholeWall });
    const std::vector<AcousticArrival> around = OfKind(Between(here, there), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u) << "ways through one opening are one arrival";
    EXPECT_GT(around[0].Route.Loss.Decibels, 5.0f);
    EXPECT_GT(around[0].Route.Metres, Vec3d::Distance(here, there));
    EXPECT_NEAR(Loudness(here, there), whole, 2.0f);
}

TEST_F(AcousticQueryTest, ZonesJoinAlikeWhicheverComesFirst)
{
    PutHalves(HallWithAShed(), std::array{ kWholeWall });
    const AcousticWays westFirst = Zones.Find(kWest)->Joins;
    Zones.Remove(kWest);
    Zones.Remove(kEast);
    PutHalves(HallWithAShed(), std::array{ kWholeWall }, true);
    const AcousticWays& eastFirst = Zones.Find(kWest)->Joins;
    ASSERT_EQ(eastFirst.size(), westFirst.size());
    for (std::size_t i = 0; i < westFirst.size(); ++i)
    {
        EXPECT_EQ(eastFirst[i].Frame, westFirst[i].Frame);
        EXPECT_EQ(eastFirst[i].Area, westFirst[i].Area);
        EXPECT_EQ(eastFirst[i].From, westFirst[i].From);
        EXPECT_EQ(eastFirst[i].To, westFirst[i].To);
    }
}

TEST_F(AcousticQueryTest, TwoDocksBetweenTwoZonesAreHeardApart)
{
    constexpr Hole kNear{ 0.5f, 1.5f, 0.0f, 2.1f };
    constexpr Hole kFar{ 4.5f, 5.5f, 0.0f, 2.1f };
    const std::array holes{ kNear, kFar };
    PutHalves(TwoRooms(holes), holes);
    const AcousticWays& joins = Zones.Find(kWest)->Joins;
    ASSERT_EQ(joins.size(), 2u);
    EXPECT_NE(joins[0].Opening, joins[1].Opening);
    EXPECT_EQ(OfKind(Between({ 4.0f, kEar, 3.0f }, { 8.5f, kEar, 3.0f }), AcousticArrivalKind::Around).size(), 2u);
}

TEST_F(AcousticQueryTest, AWallOnlyOneZoneKnowsOfShutsTheDock)
{
    const Level open = TwoRooms(std::array{ kDoor });
    const Level shut = TwoRooms({});
    const Aabb3d all = open.Bounds();
    const float middle = kRoom + kWall * 0.5f;
    const Aabb3d west(all.Min, { middle, all.Max.Y, all.Max.Z });
    const Aabb3d east({ middle, all.Min.Y, all.Min.Z }, all.Max);
    const DockEndpoint toEast = DockAcrossX(kWest, kEast, middle, kDoor);
    const DockEndpoint toWest = DockAcrossX(kEast, kWest, middle, kDoor);
    for (const bool shutInWest : { true, false })
    {
        Zones.Put(kWest, Loaded(Bake(shutInWest ? shut : open, west).Zone), { &toEast, 1 });
        Zones.Put(kEast, Loaded(Bake(shutInWest ? open : shut, east).Zone), { &toWest, 1 });
        EXPECT_TRUE(Zones.Find(kWest)->Joins.empty());
    }
}

TEST_F(AcousticQueryTest, SoundDoesNotLeaveARoomToComeBackThroughIt)
{
    constexpr Hole kNear{ 0.5f, 1.5f, 0.0f, 2.1f };
    constexpr Hole kFar{ 4.5f, 5.5f, 0.0f, 2.1f };
    Level level;
    AddShell(level, { kPitch * 3.0f - kWall, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, kWall, std::array{ kNear, kFar });
    AddWallWithHoles(level, kPitch + kRoom, kWall, std::array{ kFar });
    PutWhole(level);
    const Vec3d middleRoom(kPitch + 3.0f, kEar, 1.0f);
    const Vec3d eastRoom(kPitch * 2.0f + 3.0f, kEar, 1.0f);
    EXPECT_EQ(OfKind(Between(middleRoom, eastRoom), AcousticArrivalKind::Around).size(), 1u);
}

TEST_F(AcousticQueryTest, ATurnIsCountedWhereItIsMade)
{
    PutWhole(ThreeRooms());
    // In line with the first doorway and the near edge of the second.
    const Vec3d here(4.0f, kEar, 5.67f);
    const std::vector<AcousticArrival> around =
        OfKind(Between(here, { kPitch * 2.0f + 4.0f, kEar, 5.0f }), AcousticArrivalKind::Around);
    ASSERT_FALSE(around.empty());
    const std::span<const AcousticTurn> turns = Query.Walked().TurnsOf(around[0].Route);
    ASSERT_EQ(turns.size(), 2u);
    EXPECT_LT(turns[0].Loss.Decibels, 0.1f);
    EXPECT_GT(turns[1].Loss.Decibels, 2.0f);
}

TEST_F(AcousticQueryTest, AShortMoveAnswersFromWhereItNowStands)
{
    PutWhole(ThreeRooms());
    const Vec3d sound(kPitch * 2.0f + 5.0f, kEar, 5.0f);
    AcousticQuery fresh;
    Query.StandAt(Zones, { 3.0f, kEar, 5.5f });
    for (int step = 1; step <= 22; ++step)
    {
        const Vec3d moved(3.0f, kEar, 5.5f - 0.02f * static_cast<float>(step));
        fresh = {};
        fresh.StandAt(Zones, moved);
        const std::span<const AcousticArrival> now = fresh.Ask(sound, {});
        const std::span<const AcousticArrival> kept = Between(moved, sound);
        ASSERT_EQ(kept.size(), now.size());
        for (std::size_t i = 0; i < now.size(); ++i)
        {
            EXPECT_NEAR(kept[i].Route.Metres, now[i].Route.Metres, 0.001f);
            EXPECT_NEAR(kept[i].Route.Loss.Decibels, now[i].Route.Loss.Decibels, 0.001f);
        }
    }
}

TEST_F(AcousticQueryTest, AZoneThatComesAfterStandingIsHeardAtOnce)
{
    Query.StandAt(Zones, { 3.0f, kEar, 5.5f });
    PutWhole(TwoRooms(std::array{ kDoor }));
    EXPECT_EQ(OfKind(Query.Ask({ 9.0f, kEar, 5.5f }, {}), AcousticArrivalKind::Around).size(), 1u);
}

TEST_F(AcousticQueryTest, AZoneThatGoesAfterStandingIsNotAskedAgain)
{
    PutHalves(TwoRooms(std::array{ kDoor }), std::array{ kDoor });
    Query.StandAt(Zones, { 3.0f, kEar, 5.5f });
    Zones.Remove(kEast);
    EXPECT_TRUE(OfKind(Query.Ask({ 9.0f, kEar, 5.5f }, {}), AcousticArrivalKind::Around).empty());
}

TEST_F(AcousticQueryTest, StandingFaceToFaceAWallComesBetweenByNoMoreThanWhatBeingBehindItTakes)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    AcousticMix before;
    float most = 0.0f;
    float mostOfHighs = 0.0f;
    for (int step = 0; step <= 40; ++step)
    {
        const float z = kDoor.ZMax - 0.4f + 0.02f * static_cast<float>(step);
        const Vec3d here(4.0f, kEar, z);
        const AcousticMix now = MixArrivals(Between(here, { 8.2f, kEar, z }), here, FallingOff);
        if (step > 0)
        {
            most = std::max(most, std::abs(20.0f * std::log10(now.Gain / before.Gain)));
            mostOfHighs = std::max(mostOfHighs, std::abs(20.0f * std::log10(now.HighGain / before.HighGain)));
        }
        before = now;
    }
    EXPECT_GT(most, 0.5f) << "docs/audio/acoustic-query.md says this steps";
    EXPECT_LT(most, 2.0f);
    EXPECT_LT(mostOfHighs, 4.5f);
}

TEST_F(AcousticQueryTest, ATurnInANarrowOpeningTakesMore)
{
    const auto lossBy = [this](const Hole& hole)
    {
        PutWhole(TwoRooms(std::array{ hole }));
        const std::vector<AcousticArrival> around =
            OfKind(Between({ 4.0f, kEar, 5.5f }, { 8.2f, kEar, 5.5f }), AcousticArrivalKind::Around);
        EXPECT_EQ(around.size(), 1u);
        return around.empty() ? 0.0f : around[0].Route.Loss.Decibels;
    };
    // Both end at the same edge, so sound turns as far in either.
    const float wide = lossBy({ 1.5f, 3.5f, 0.0f, 2.1f });
    const float narrow = lossBy({ 3.1f, 3.5f, 0.0f, 2.1f });
    EXPECT_GT(narrow, wide + 1.0f);
}

TEST_F(AcousticQueryTest, WhereZonesOverlapEitherWillDo)
{
    const Level level = TwoRooms(std::array{ kDoor });
    PutWhole(level);
    const Vec3d here(3.0f, kEar, 5.5f);
    const float alone = Loudness(here, { 9.0f, kEar, 5.5f });
    const Aabb3d all = level.Bounds();
    Zones.Put(kEast, Loaded(Bake(level, Aabb3d(all.Min, { kRoom, all.Max.Y, all.Max.Z })).Zone), {});
    ASSERT_EQ((Query.StandAt(Zones, here), Query.Walked().Places().size()), 2u);
    EXPECT_EQ(OfKind(Between(here, { 9.0f, kEar, 5.5f }), AcousticArrivalKind::Around).size(), 1u);
    EXPECT_NEAR(Loudness(here, { 9.0f, kEar, 5.5f }), alone, 1.0f);
}

TEST_F(AcousticQueryTest, DeepInsideSomethingSolidIsInNoPlace)
{
    Level level;
    AddShell(level, { 12.0f, kHeight, 12.0f });
    level.AddSolid({ 4.0f, 0.0f, 4.0f }, { 8.0f, kHeight, 8.0f });
    PutWhole(level);
    Query.StandAt(Zones, { 2.0f, kEar, 2.0f });
    std::vector<AcousticPlace> places;
    Query.Walked().FindPlaces({ 4.2f, kEar, 6.0f }, places);
    EXPECT_EQ(places.size(), 1u);
    Query.Walked().FindPlaces({ 5.05f, kEar, 6.0f }, places);
    EXPECT_TRUE(places.empty());
}

TEST_F(AcousticQueryTest, SoundsMadeAgainstASurfaceAreOnTheSideTheyAreHeardFrom)
{
    PutWhole(TwoRooms({}));
    for (const Vec3d& against : { Vec3d(3.0f, 0.0f, 3.0f), Vec3d(kRoom, kEar, 3.0f), Vec3d(kRoom + 0.02f, kEar, 3.0f) })
    {
        const auto heard = Between({ 2.0f, kEar, 2.0f }, against);
        ASSERT_EQ(heard.size(), 1u);
        EXPECT_EQ(heard[0].Kind, AcousticArrivalKind::Direct);
    }
}

namespace
{
// Boxes of air in a row along x, each open to the next, with no surface anywhere.
AcousticZone RowOfNodes(std::uint32_t count, float metresEach)
{
    AcousticZone zone;
    zone.Cells.Lattice = { .Zone = Aabb3d({ 0.0f, 0.0f, 0.0f }, { metresEach, metresEach, metresEach }),
                           .Step = metresEach,
                           .Levels = 0 };
    zone.Cells.Cells = { AcousticCell(AcousticCellKind::Clear, 0) };
    zone.Cells.FirstAirPoint = { 0 };
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const float x = static_cast<float>(i) * metresEach;
        const Aabb3d bounds({ x, 0.0f, 0.0f }, { x + metresEach, metresEach, metresEach });
        zone.Nodes.push_back({ .Centre = bounds.Center(), .Bounds = bounds });
        if (i == 0)
            continue;
        AcousticOpening opening{ .NodeA = i - 1, .NodeB = i, .Frame = {}, .Area = 1.0f, .Depth = 0.0f };
        opening.Frame.Origin = Vec3d(x, metresEach * 0.5f, metresEach * 0.5f);
        opening.Frame.Normal = Vec3d(1.0f, 0.0f, 0.0f);
        opening.Frame.Right = Vec3d(0.0f, 0.0f, -1.0f);
        opening.Frame.HalfExtents = Vec2d(metresEach * 0.5f, metresEach * 0.5f);
        zone.Openings.push_back(opening);
    }
    return zone;
}

// Air all through, in one node.
AcousticZone OpenAir(const Aabb3d& bounds)
{
    AcousticZone zone = RowOfNodes(1, bounds.Size().X);
    zone.Cells.Lattice.Zone = bounds;
    return zone;
}

AcousticWalk::Reach ReachIn(AcousticZone zone)
{
    AcousticZones zones;
    zones.Put(kWest, Loaded(std::move(zone)), {});
    AcousticWalk walk;
    walk.StandAt(zones, { 0.01f, 0.01f, 0.01f });
    return walk.Reached();
}
} // namespace

constexpr float kDoorway = (kDoor.ZMin + kDoor.ZMax) * 0.5f;
constexpr AcousticLoss kShut{ .Decibels = 30.0f, .HighDecibels = 45.0f };

TEST_F(AcousticQueryTest, StraightThroughAShutDoorwayIsHeardOnceAndLosesWhatTheDoorStops)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    Shut(kWest, kDoorway, kShut);
    const auto heard = Between({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f });
    ASSERT_EQ(heard.size(), 1u);
    EXPECT_EQ(heard[0].Kind, AcousticArrivalKind::Through);
    EXPECT_FLOAT_EQ(heard[0].Route.Loss.Decibels, kShut.Decibels);
    EXPECT_FLOAT_EQ(heard[0].Route.Loss.HighDecibels, kShut.HighDecibels);
}

TEST_F(AcousticQueryTest, RoundThroughAShutDoorwayLosesWhatTheDoorStopsAsWell)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d here(3.0f, kEar, 5.5f);
    const Vec3d there(9.0f, kEar, 5.5f);
    const std::vector<AcousticArrival> open = OfKind(Between(here, there), AcousticArrivalKind::Around);
    Shut(kWest, kDoorway, kShut);
    const std::vector<AcousticArrival> shut = OfKind(Between(here, there), AcousticArrivalKind::Around);
    ASSERT_EQ(open.size(), 1u);
    ASSERT_EQ(shut.size(), 1u);
    EXPECT_NEAR(shut[0].Route.Loss.Decibels, open[0].Route.Loss.Decibels + kShut.Decibels, 0.01f);
    EXPECT_NEAR(shut[0].Route.Loss.HighDecibels, open[0].Route.Loss.HighDecibels + kShut.HighDecibels, 0.01f);

    Shut(kWest, kDoorway, {});
    const std::vector<AcousticArrival> again = OfKind(Between(here, there), AcousticArrivalKind::Around);
    ASSERT_EQ(again.size(), 1u);
    EXPECT_EQ(again[0].Route.Loss, open[0].Route.Loss);
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
}

TEST_F(AcousticQueryTest, WithTheNearerDoorwayShutASoundComesByTheOther)
{
    constexpr Hole kNear{ 0.5f, 1.5f, 0.0f, 2.1f };
    constexpr Hole kFar{ 4.5f, 5.5f, 0.0f, 2.1f };
    PutWhole(TwoRooms(std::array{ kNear, kFar }));
    const Vec3d here(3.0f, kEar, 0.8f);
    const Vec3d there(9.0f, kEar, 0.8f);
    ASSERT_EQ(Between(here, there)[0].Kind, AcousticArrivalKind::Direct);
    Shut(kWest, 1.0f, kShut);
    const std::vector<AcousticArrival> around = OfKind(Between(here, there), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u);
    EXPECT_GT(around[0].Route.FirstPoint.Z, 4.0f);
    EXPECT_LT(around[0].Route.Loss.Decibels, kShut.Decibels);
}

TEST_F(AcousticQueryTest, PastACurtainASoundStillComesRoundTheShutDoorBehindIt)
{
    constexpr Hole kSide{ 4.5f, 5.5f, 0.0f, 2.1f };
    Level level;
    AddShell(level, { kPitch * 3.0f - kWall, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, kWall, std::array{ kDoor });
    AddWallWithHoles(level, kPitch + kRoom, kWall, std::array{ kDoor, kSide });
    PutWhole(level);
    const AcousticWays& ways = Zones.Find(kWest)->Ways;
    const auto shut = [&](float x, const AcousticLoss& loss) {
        for (const AcousticWay& way : ways)
            if (std::abs(way.Frame.Origin.X - x) < 1.0f && std::abs(way.Frame.Origin.Z - kDoorway) < 0.5f)
                Zones.Block(kWest, way, loss, DoorIn(way));
    };
    constexpr AcousticLoss kCurtain{ .Decibels = 5.0f, .HighDecibels = 7.5f };
    shut(kRoom, kCurtain);
    shut(kPitch + kRoom, kShut);

    const auto heard = Between({ 1.0f, 1.0f, 3.0f }, { kPitch * 2.0f + 3.0f, 1.0f, 3.0f });
    EXPECT_FLOAT_EQ(heard[0].Route.Loss.Decibels, kCurtain.Decibels + kShut.Decibels);
    const std::vector<AcousticArrival> around = OfKind(heard, AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u);
    EXPECT_GT(around[0].Route.Loss.Decibels, kCurtain.Decibels);
    EXPECT_LT(around[0].Route.Loss.Decibels, kShut.Decibels);
}

TEST_F(AcousticQueryTest, ADoorTwoZonesKnowOfTakesTheMoreOfWhatEachMeasured)
{
    const Level rooms = TwoRooms(std::array{ kDoor });
    PutWhole(rooms);
    Zones.Put(kEast, Loaded(Bake(rooms).Zone), {});
    constexpr EntityId kDoorEntity{ 40, 1 };
    constexpr AcousticLoss kLess{ .Decibels = 10.0f, .HighDecibels = 15.0f };
    Zones.Block(kWest, Zones.Find(kWest)->Ways.front(), kLess, kDoorEntity);
    Zones.Block(kEast, Zones.Find(kEast)->Ways.front(), kShut, kDoorEntity);
    EXPECT_FLOAT_EQ(Between({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f })[0].Route.Loss.Decibels, kShut.Decibels);
}

TEST_F(AcousticQueryTest, TwoDoorsTwoZonesKnowOfCountOnceEach)
{
    Level level;
    AddShell(level, { kPitch * 3.0f - kWall, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, kWall, std::array{ kDoor });
    AddWallWithHoles(level, kPitch + kRoom, kWall, std::array{ kDoor });
    PutWhole(level);
    Zones.Put(kEast, Loaded(Bake(level).Zone), {});
    for (const ZoneId zone : { kWest, kEast })
        for (const AcousticWay& way : Zones.Find(zone)->Ways)
            Zones.Block(zone, way, kShut, { way.Frame.Origin.X < kPitch ? 41u : 40u, 1 });
    ASSERT_EQ(Zones.BlockedRectangles().size(), 4u);
    const auto heard = Between({ 1.0f, 1.0f, 3.0f }, { kPitch * 2.0f + 3.0f, 1.0f, 3.0f });
    EXPECT_FLOAT_EQ(heard[0].Route.Loss.Decibels, kShut.Decibels * 2.0f);
}

TEST_F(AcousticQueryTest, RoundTheEndOfWhatShutsTheLineIsAWayRound)
{
    constexpr Hole kBeside{ 4.5f, 5.5f, 0.0f, 2.1f };
    PutWhole(TwoRooms(std::array{ kDoor, kBeside }));
    constexpr EntityId kCrate{ 40, 1 };
    constexpr AcousticLoss kClipped{ .Decibels = 0.5f, .HighDecibels = 0.75f };
    for (const AcousticWay& way : Zones.Find(kWest)->Ways)
        Zones.Block(kWest, way, std::abs(way.Frame.Origin.Z - kDoorway) < 0.5f ? kShut : kClipped, kCrate);

    const auto heard = Between({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f });
    EXPECT_FLOAT_EQ(heard[0].Route.Loss.Decibels, kShut.Decibels);
    const std::vector<AcousticArrival> around = OfKind(heard, AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u) << "the crate only clips the doorway beside";
    EXPECT_LT(around[0].Route.Loss.Decibels, kShut.Decibels);
}

TEST_F(AcousticQueryTest, ADoorThatShutsFartherOnSendsSoundAnotherWayAtOnce)
{
    constexpr Hole kFirst{ 0.5f, 1.5f, 0.0f, 2.1f };
    constexpr Hole kFar{ 4.5f, 5.5f, 0.0f, 2.1f };
    Level level;
    AddShell(level, { kPitch * 4.0f - kWall, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, kWall, std::array{ kFar });
    AddWallWithHoles(level, kPitch + kRoom, kWall, std::array{ kFirst, kFar });
    AddWallWithHoles(level, kPitch * 2.0f + kRoom, kWall, std::array{ kFar });
    PutWhole(level);
    const Vec3d there(kPitch * 3.0f + 3.0f, kEar, 0.5f);
    Query.StandAt(Zones, { 3.0f, kEar, 0.5f });
    ASSERT_EQ(OfKind(Query.Ask(there, {}), AcousticArrivalKind::Around).size(), 1u);

    const AcousticWays& ways = Zones.Find(kWest)->Ways;
    const auto fartherOn = std::ranges::find_if(ways, [](const AcousticWay& way) {
        return std::abs(way.Frame.Origin.X - (kPitch + kRoom)) < 1.0f && way.Frame.Origin.Z > kRoom * 0.5f;
    });
    ASSERT_NE(fartherOn, ways.end());
    Zones.Block(kWest, *fartherOn, kShut, DoorIn(*fartherOn));
    const std::vector<AcousticArrival> around = OfKind(Query.Ask(there, {}), AcousticArrivalKind::Around);
    ASSERT_EQ(around.size(), 1u);
    EXPECT_LT(around[0].Route.Loss.Decibels, kShut.Decibels);
}

TEST_F(AcousticQueryTest, ADoorBetweenTwoZonesStopsSoundBothWays)
{
    for (const ZoneId from : { kWest, kEast })
    {
        PutHalves(TwoRooms(std::array{ kDoor }), std::array{ kDoor });
        Shut(from, kDoorway, kShut);
        const Vec3d here(3.0f, kEar, 5.5f);
        const Vec3d there(9.0f, kEar, 5.5f);
        for (const auto& [ear, sound] : { std::pair{ here, there }, std::pair{ there, here } })
        {
            const std::vector<AcousticArrival> around = OfKind(Between(ear, sound), AcousticArrivalKind::Around);
            ASSERT_EQ(around.size(), 1u);
            EXPECT_GT(around[0].Route.Loss.Decibels, kShut.Decibels);
        }
    }
}

TEST_F(AcousticQueryTest, AZoneThatGoesTakesWhatStoodInItsDoorwaysWithIt)
{
    const Level rooms = TwoRooms(std::array{ kDoor });
    PutHalves(rooms, std::array{ kDoor });
    Shut(kWest, kDoorway, kShut);
    ASSERT_EQ(Zones.BlockedRectangles().size(), 1u);
    Zones.Remove(kEast);
    EXPECT_TRUE(Zones.BlockedRectangles().empty());
    PutHalves(rooms, std::array{ kDoor });
    EXPECT_EQ(Between({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f })[0].Kind, AcousticArrivalKind::Direct);
}

TEST_F(AcousticQueryTest, ADoorThatHardlyMovesIsHeardWithoutWalkingAgain)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d here(1.0f, 1.0f, 3.0f);
    const Vec3d there(11.0f, 1.0f, 3.0f);
    Shut(kWest, kDoorway, { .Decibels = 10.0f, .HighDecibels = 10.0f });
    const std::uint64_t walked = Zones.BlockingVersion();
    Shut(kWest, kDoorway, { .Decibels = 12.0f, .HighDecibels = 12.0f });
    EXPECT_EQ(Zones.BlockingVersion(), walked);
    EXPECT_FLOAT_EQ(Between(here, there)[0].Route.Loss.Decibels, 12.0f);
    Shut(kWest, kDoorway, { .Decibels = 13.5f, .HighDecibels = 13.5f });
    EXPECT_NE(Zones.BlockingVersion(), walked) << "small moves add up";
}

TEST(AcousticWalk, SaysWhatStoppedIt)
{
    EXPECT_EQ(ReachIn(RowOfNodes(10, 1.0f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(150, 1.0f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(152, 1.0f)), AcousticWalk::Reach::MostMetres);
    EXPECT_EQ(ReachIn(RowOfNodes(AcousticWalk::kMostNodes + 1, 0.05f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(AcousticWalk::kMostNodes + 2, 0.05f)), AcousticWalk::Reach::MostNodes);
}

TEST(AcousticWalk, GoesNoFartherThanItIsToldTo)
{
    AcousticZones zones;
    zones.Put(kWest, Loaded(RowOfNodes(10, 1.0f)), {});
    AcousticWalk walk;
    const auto routesTo = [&walk](AcousticPlace place)
    { return walk.RoutesTo({ static_cast<float>(place) + 0.5f, 0.5f, 0.5f }, { &place, 1 }).size(); };
    const Vec3d here(0.5f, 0.5f, 0.5f);
    walk.StandAt(zones, here, 3.0f);
    EXPECT_EQ(walk.Reached(), AcousticWalk::Reach::MostMetres);
    EXPECT_EQ(routesTo(3), 1u) << "its opening is 2.5 m off";
    EXPECT_EQ(routesTo(4), 0u) << "and the next one 3.5 m";
    walk.StandAt(zones, here);
    EXPECT_EQ(routesTo(9), 1u) << "walked again to go farther";
}

namespace
{
// A row of two whose opening is half a metre before the end of the first, so that what stands past it counts as
// in the first still.
AcousticRoute PastTheOpening(float metresPast)
{
    AcousticZone zone = RowOfNodes(2, 4.0f);
    zone.Openings[0].Frame.Origin.X = 2.0f;
    AcousticZones zones;
    zones.Put(kWest, Loaded(std::move(zone)), {});
    AcousticWalk walk;
    walk.StandAt(zones, { 2.0f + metresPast, 2.0f, 2.0f });
    const AcousticPlace beyond = 1;
    const std::span<const AcousticRoute> routes = walk.RoutesTo({ 7.0f, 2.0f, 2.0f }, { &beyond, 1 });
    return routes.empty() ? AcousticRoute{} : routes[0];
}
} // namespace

TEST(AcousticWalk, WhatStandsInAnOpeningIsNotSentBackToIt)
{
    const AcousticRoute in = PastTheOpening(0.9f);
    EXPECT_NEAR(in.Metres, 4.1f, 0.001f);
    EXPECT_EQ(in.Loss.Decibels, 0.0f);
    const AcousticRoute past = PastTheOpening(1.1f);
    EXPECT_NEAR(past.Metres, 1.1f + 5.0f, 0.001f);
    EXPECT_GT(past.Loss.Decibels, 5.0f);
}

TEST(AcousticJoins, AGapSmallerThanTheSpacingCanBeMissedOnlyPastTheLimit)
{
    // A wall across the dock with one slot, half a metre high and off the middle of a cell of the larger dock.
    const auto joinsOf = [](float size)
    {
        Level level;
        level.AddSolid({ -0.1f, 0.0f, 0.0f }, { 0.1f, 1.0f, size });
        level.AddSolid({ -0.1f, 1.5f, 0.0f }, { 0.1f, size, size });
        const DockEndpoint dock = DockAcrossX(kWest, kEast, 0.0f, { 0.0f, size, 0.0f, size });
        AcousticZones zones;
        zones.Put(kEast, Loaded(Bake(level, Aabb3d({ 0.0f, 0.0f, 0.0f }, { 4.0f, size, size })).Zone), {});
        zones.Put(kWest, Loaded(Bake(level, Aabb3d({ -4.0f, 0.0f, 0.0f }, { 0.0f, size, size })).Zone), { &dock, 1 });
        return zones.Find(kWest)->Joins.size();
    };
    EXPECT_EQ(joinsOf(8.0f), 1u) << "kMaxDockSamples places exactly kDockSampleSpacing apart";
    EXPECT_EQ(joinsOf(24.0f), 0u);
}

TEST(AcousticJoins, ALargeDockIsTestedMoreSparselyAndStillJoinedWhole)
{
    constexpr float kSize = 300.0f;
    AcousticZones zones;
    zones.Put(kEast, Loaded(OpenAir(Aabb3d({ 0.0f, 0.0f, 0.0f }, { kSize, kSize, kSize }))), {});
    const DockEndpoint dock = DockAcrossX(kWest, kEast, 0.0f, { 0.0f, kSize, 0.0f, kSize });
    zones.Put(kWest, Loaded(OpenAir(Aabb3d({ -kSize, 0.0f, 0.0f }, { 0.0f, kSize, kSize }))), { &dock, 1 });
    const AcousticWays& joins = zones.Find(kWest)->Joins;
    ASSERT_EQ(joins.size(), 1u);
    EXPECT_NEAR(joins[0].Area, kSize * kSize, 1.0f);
    EXPECT_NEAR(joins[0].Frame.HalfExtents.X, kSize * 0.5f, 0.01f);
}

TEST_F(AcousticQueryTest, AnEdgeTakesItsShareHoweverSoundGoes)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d inside(3.0f, kEar, 5.5f);
    const Vec3d beside(4.0f, kEar, 5.5f);
    const Vec3d beyond(9.2f, kEar, 5.5f);
    const float clear = Loudness(beside, inside);
    const float blocked = Loudness(beyond, inside);
    Transform3f place = Transform3f::Identity();
    place.Position = inside;
    const Collider sensor{ .Shape = CollisionShape::MakeBox({ 0.5f, 0.5f, 0.5f }), .IsTrigger = true };
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 10.0f }, sensor, place);
    EXPECT_NEAR(Loudness(beside, inside), clear - 10.0f, 0.01f);
    EXPECT_NEAR(Loudness(beyond, inside), blocked - 10.0f, 0.01f);
    EXPECT_NEAR(Loudness(inside, beyond), blocked - 10.0f, 0.5f);
    EXPECT_EQ(Between(beside, inside).front().Route.Loss.HighDecibels, 15.0f) << "duller as well";
}

TEST_F(AcousticQueryTest, AnEdgeThatGivesBackIsNeverLouderThanInTheClear)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d inside(3.0f, kEar, 5.5f);
    const Vec3d beyond(9.2f, kEar, 5.5f);
    const float blocked = Loudness(beyond, inside);
    Transform3f place = Transform3f::Identity();
    place.Position = inside;
    const Collider sensor{ .Shape = CollisionShape::MakeBox({ 0.5f, 0.5f, 0.5f }), .IsTrigger = true };
    Zones.Volumes.Add(AcousticEdge{ .Decibels = -4.0f }, sensor, place);
    EXPECT_NEAR(Loudness(beyond, inside), blocked + 4.0f, 0.01f);
    Zones.Volumes.Add(AcousticEdge{ .Decibels = -100.0f }, sensor, place);
    const std::span<const AcousticArrival> arrivals = Between(beyond, inside);
    for (const AcousticArrival& arrival : arrivals)
        EXPECT_EQ(arrival.Route.Loss, AcousticLoss{});
    EXPECT_NEAR(Loudness(beyond, inside), 20.0f * std::log10(FallingOff(Vec3d::Distance(inside, beyond))), 0.01f);
}

TEST_F(AcousticQueryTest, AnEdgeCountsWithoutAnyZones)
{
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 10.0f },
                      { .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true }, Transform3f::Identity());
    const std::span<const AcousticArrival> arrivals = Between({}, { 5.0f, 0.0f, 0.0f });
    ASSERT_EQ(arrivals.size(), 1u);
    EXPECT_EQ(arrivals.front().Route.Loss.Decibels, 10.0f);
}
