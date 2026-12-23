#include "../support/AcousticBaking.h"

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
    void PutHalves(const Level& level, const Hole& dock)
    {
        const Aabb3d all = level.Bounds();
        const float middle = kRoom + kWall * 0.5f;
        AcousticBakeResult west = Bake(level, Aabb3d(all.Min, { middle, all.Max.Y, all.Max.Z }));
        AcousticBakeResult east = Bake(level, Aabb3d({ middle, all.Min.Y, all.Min.Z }, all.Max));
        const DockEndpoint toEast = DockAcrossX(kWest, kEast, middle, dock);
        const DockEndpoint toWest = DockAcrossX(kEast, kWest, middle, dock);
        Zones.Put(kWest, Loaded(std::move(west.Zone)), { &toEast, 1 });
        Zones.Put(kEast, Loaded(std::move(east.Zone)), { &toWest, 1 });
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
    const SolidLoss wall;
    EXPECT_NEAR(heard[0].Route.Loss.Decibels, wall.DecibelsPerSolid + wall.DecibelsPerMetre * kWall, 0.01f);
    EXPECT_GT(heard[0].Route.Loss.HighDecibels, heard[0].Route.Loss.Decibels);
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
    std::vector<AcousticTurn> turns;
    Query.Around().AppendTurns(around[0].Route, turns);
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
        EXPECT_NEAR(heard, before, 0.25f) << "at z " << z;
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
    PutHalves(level, kDoor);
    EXPECT_EQ(OfKind(Between(here, there), AcousticArrivalKind::Around).size(), 1u);
    EXPECT_NEAR(Loudness(here, there), whole, 1.0f);
}

TEST_F(AcousticQueryTest, AZoneThatGoesTakesTheWayRoundWithIt)
{
    PutHalves(TwoRooms(std::array{ kDoor }), kDoor);
    const Vec3d here(3.0f, kEar, 5.5f);
    const Vec3d there(9.0f, kEar, 5.5f);
    ASSERT_EQ(OfKind(Between(here, there), AcousticArrivalKind::Around).size(), 1u);
    Zones.Remove(kEast);
    EXPECT_TRUE(Zones.Find(kWest)->Joins.empty());
    EXPECT_TRUE(OfKind(Between(here, there), AcousticArrivalKind::Around).empty());
}

TEST_F(AcousticQueryTest, ADockOverAWallJoinsOnlyWhereItIsOpen)
{
    constexpr Hole kWholeWall{ 0.0f, kRoom, 0.0f, kHeight };
    PutHalves(TwoRooms(std::array{ kDoor, kWindow }), kWholeWall);
    const AcousticWays& joins = Zones.Find(kWest)->Joins;
    ASSERT_EQ(joins.size(), 2u);
    for (const AcousticWay& join : joins)
        EXPECT_LT(join.Area, 3.0f);
    EXPECT_EQ(Zones.Find(kEast)->Joins.size(), 2u);
}

TEST_F(AcousticQueryTest, AShortMoveAnswersFromWhereItNowStands)
{
    PutWhole(TwoRooms(std::array{ kDoor }));
    const Vec3d sound(9.0f, kEar, 5.5f);
    (void)Between({ 3.0f, kEar, 5.5f }, sound);
    const Vec3d moved(3.0f, kEar, 5.5f - AcousticWalk::kStride * 0.9f);
    const float kept = Loudness(moved, sound);
    Query = {};
    EXPECT_NEAR(kept, Loudness(moved, sound), 0.05f);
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

TEST(AcousticWalk, SaysWhatStoppedIt)
{
    EXPECT_EQ(ReachIn(RowOfNodes(10, 1.0f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(150, 1.0f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(152, 1.0f)), AcousticWalk::Reach::MostMetres);
    EXPECT_EQ(ReachIn(RowOfNodes(AcousticWalk::kMostNodes + 1, 0.05f)), AcousticWalk::Reach::Everywhere);
    EXPECT_EQ(ReachIn(RowOfNodes(AcousticWalk::kMostNodes + 2, 0.05f)), AcousticWalk::Reach::MostNodes);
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
