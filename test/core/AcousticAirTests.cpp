// A place in open air is never answered as solid, and a place in something solid never as air.

#include "../../engine/src/assets/cook/AcousticAirGraph.h"
#include "../../engine/src/assets/cook/AcousticCellDivision.h"
#include "../support/AcousticBaking.h"

#include <jobs/JobSystem.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <ostream>
#include <string>
#include <vector>

using namespace WalledRooms;

namespace
{
    // Nearer a surface than this, in metres, either answer will do.
    constexpr float kSkin = 5e-3f;

    struct Answers
    {
        std::uint32_t InAir = 0;
        std::uint32_t InSolid = 0;
        std::uint32_t AirCalledSolid = 0;
        std::uint32_t SolidCalledAir = 0;
        Vec3d FirstWrong;
    };

    // Asks at places spread through the zone at uneven steps, so that none keeps to a grid.
    Answers AskThroughout(const AcousticZone& zone, const std::function<float(const Vec3d&)>& depthInSolid)
    {
        constexpr std::uint32_t kPlaces = 20000;
        constexpr Vec3dd kStrides(0.8191725133961645, 0.6710436067037893, 0.5497004779019703);
        const Aabb3d& bounds = zone.Cells.Lattice.Zone;
        Answers answers;
        for (std::uint32_t i = 1; i <= kPlaces; ++i)
        {
            Vec3d place = bounds.Min;
            for (int axis = 0; axis < 3; ++axis)
            {
                const double along = static_cast<double>(i) * kStrides[axis];
                place[axis] += bounds.Size()[axis] * static_cast<float>(along - std::floor(along));
            }
            const float depth = depthInSolid(place);
            if (std::abs(depth) < kSkin)
                continue;
            const bool found = FindAcousticNode(zone, place) != kNoAcousticNode;
            ++(depth < 0.0f ? answers.InAir : answers.InSolid);
            if (found == (depth < 0.0f))
                continue;
            if (answers.AirCalledSolid + answers.SolidCalledAir == 0)
                answers.FirstWrong = place;
            ++(found ? answers.SolidCalledAir : answers.AirCalledSolid);
        }
        return answers;
    }

    struct Swept
    {
        const char* Name;
        std::function<Level()> Build;
        AcousticBakeParams Params = {};
        // Of all the places asked at. None where the cells were cut as small as they needed to be.
        std::uint32_t MayBeWrong = 0;
    };

    void PrintTo(const Swept& swept, std::ostream* out) { *out << swept.Name; }

    // Fifty metres square and 2.2 m high, deep in rock. The face two cells of 6.4 m share is 1 m above
    // its floor and 1.2 m below its ceiling.
    Level HallInRock()
    {
        constexpr float kHall = 50.0f, kFloor = 5.2f, kCeiling = 7.4f, kTop = 12.6f;
        Level level;
        level.AddSolid({ -kWall, -kWall, -kWall }, { kHall + kWall, kFloor, kHall + kWall });
        level.AddSolid({ -kWall, kCeiling, -kWall }, { kHall + kWall, kTop, kHall + kWall });
        level.AddSolid({ -kWall, kFloor, -kWall }, { 0.0f, kCeiling, kHall + kWall });
        level.AddSolid({ kHall, kFloor, -kWall }, { kHall + kWall, kCeiling, kHall + kWall });
        level.AddSolid({ 0.0f, kFloor, -kWall }, { kHall, kCeiling, 0.0f });
        level.AddSolid({ 0.0f, kFloor, kHall }, { kHall, kCeiling, kHall + kWall });
        return level;
    }

    Level TurnedRooms()
    {
        Level level = TwoRooms(std::array{ kDoor });
        level.TurnAboutUp(30.0f);
        return level;
    }

    Level TurnedFurnishedRooms()
    {
        Level level = FurnishedRooms();
        level.TurnAboutUp(12.0f);
        return level;
    }

    Level RoomsTenKilometresAway()
    {
        Level level = TwoRooms(std::array{ kDoor });
        level.Move({ 10000.0f, 0.0f, -10000.0f });
        return level;
    }

    // Two metres square and four hundred high.
    Level Shaft()
    {
        Level level;
        AddShell(level, { 2.0f, 400.0f, 2.0f });
        return level;
    }

    // Eighty metres square and half a metre high.
    Level CrawlSpace()
    {
        Level level;
        AddShell(level, { 80.0f, 0.5f, 80.0f });
        return level;
    }

    // A floor of low ridges running along z, flat enough that a large cell holds it whole.
    constexpr float kRidge = 0.3f;
    constexpr float kRidgeHalf = 2.0f;  // metres from a trough to the crest beside it

    float RidgeAt(float x)
    {
        const float along = std::fmod(std::abs(x) / kRidgeHalf, 2.0f);
        return kRidge * (along < 1.0f ? along : 2.0f - along);
    }

    Level RidgedHall()
    {
        constexpr int kStrips = 24;
        constexpr float kHall = kRidgeHalf * kStrips, kBottom = -kWall, kCeiling = 4.0f;
        Level level;
        level.AddSolid({ -kWall, kCeiling, -kWall }, { kHall + kWall, kCeiling + kWall, kHall + kWall });
        level.AddSolid({ -kWall, kBottom, -kWall }, { 0.0f, kCeiling, kHall + kWall });
        level.AddSolid({ kHall, kBottom, -kWall }, { kHall + kWall, kCeiling, kHall + kWall });
        level.AddSolid({ 0.0f, kBottom, -kWall }, { kHall, kCeiling, 0.0f });
        level.AddSolid({ 0.0f, kBottom, kHall }, { kHall, kCeiling, kHall + kWall });
        const auto addQuad = [&](const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d) {
            level.Triangles.push_back({ a, b, c });
            level.Triangles.push_back({ a, c, d });
        };
        for (int strip = 0; strip < kStrips; ++strip)
        {
            const float x0 = kRidgeHalf * static_cast<float>(strip), x1 = x0 + kRidgeHalf;
            const float y0 = RidgeAt(x0), y1 = RidgeAt(x1);
            addQuad({ x0, y0, 0.0f }, { x0, y0, kHall }, { x1, y1, kHall }, { x1, y1, 0.0f });
            addQuad({ x0, kBottom, 0.0f }, { x1, kBottom, 0.0f }, { x1, kBottom, kHall }, { x0, kBottom, kHall });
            addQuad({ x0, kBottom, 0.0f }, { x0, y0, 0.0f }, { x1, y1, 0.0f }, { x1, kBottom, 0.0f });
            addQuad({ x0, kBottom, kHall }, { x1, kBottom, kHall }, { x1, y1, kHall }, { x0, y0, kHall });
        }
        addQuad({ 0.0f, kBottom, 0.0f }, { 0.0f, kBottom, kHall }, { 0.0f, 0.0f, kHall }, { 0.0f, 0.0f, 0.0f });
        addQuad({ kHall, kBottom, 0.0f }, { kHall, 0.0f, 0.0f }, { kHall, 0.0f, kHall }, { kHall, kBottom, kHall });
        return level;
    }

    const std::vector<Swept>& SweptLevels()
    {
        static const std::vector<Swept> levels = {
            { "TwoRooms", [] { return TwoRooms(std::array{ kDoor, kWindow }); } },
            { "TurnedRooms", TurnedRooms },
            { "HallInRock", HallInRock },
            { "FurnishedRooms", FurnishedRooms },
            { "TurnedFurnishedRooms", TurnedFurnishedRooms },
            { "RoomsWithFewCells", [] { return TwoRooms(std::array{ kDoor, kWindow }); }, { .MaxCells = 300 } },
            { "HallWithFewCells", HallInRock, { .MaxCells = 1000 } },
            { "FurnishedRoomsWithFewCells", TurnedFurnishedRooms, { .MaxCells = 2000 }, 10 },
            { "RoomsTenKilometresAway", RoomsTenKilometresAway },
            { "Shaft", Shaft },
            { "CrawlSpace", CrawlSpace },
        };
        return levels;
    }

    class AcousticAirOf : public testing::TestWithParam<Swept>
    {
    };
}

TEST_P(AcousticAirOf, IsToldFromItsSolidsEverywhere)
{
    const Level level = GetParam().Build();
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult result = Bake(level, GetParam().Params, &jobs);
    const Answers answers = AskThroughout(result.Zone, [&](const Vec3d& place) { return level.DepthInSolid(place); });
    EXPECT_GT(answers.InAir, 1000u);
    EXPECT_GT(answers.InSolid, 100u);
    const Vec3d& wrong = answers.FirstWrong;
    EXPECT_LE(answers.AirCalledSolid, GetParam().MayBeWrong) << "first at " << wrong.X << ' ' << wrong.Y << ' ' << wrong.Z;
    EXPECT_EQ(answers.SolidCalledAir, 0u) << "first at " << wrong.X << ' ' << wrong.Y << ' ' << wrong.Z;
}

INSTANTIATE_TEST_SUITE_P(Each, AcousticAirOf, testing::ValuesIn(SweptLevels()),
                         [](const testing::TestParamInfo<Swept>& each) { return std::string(each.param.Name); });

TEST(AcousticAir, ARidgedFloorIsToldFromTheAirOverIt)
{
    const Level level = RidgedHall();
    const AcousticBakeResult result = Bake(level);
    const Answers answers = AskThroughout(result.Zone, [&](const Vec3d& place) {
        const float inFloor = place.X > 0.0f && place.Z > 0.0f ? RidgeAt(place.X) - place.Y : -1.0f;
        return std::max(level.DepthInSolid(place), inFloor);
    });
    EXPECT_GT(answers.InAir, 1000u);
    EXPECT_EQ(answers.AirCalledSolid, 0u);
    EXPECT_EQ(answers.SolidCalledAir, 0u);
}

TEST(AcousticAir, ThinWallPartsNodesWhereverInACellItStands)
{
    constexpr float kThin = 0.03f;
    constexpr float kCellFrom = 5.8f;
    constexpr float kCell = 0.4f;
    for (const float share : { 0.02f, 0.1f, 0.2f, 0.5f, 0.75f, 0.85f, 0.95f })
    {
        const float wall = kCellFrom + share * kCell;
        Level level;
        AddShell(level, { 12.0f, kHeight, kRoom });
        level.AddSolid({ wall, 0.0f, 0.0f }, { wall + kThin, kHeight, kRoom });
        const AcousticBakeResult result = Bake(level);
        ASSERT_EQ(result.Zone.Nodes.size(), 2u) << share;
        const std::uint32_t before = FindAcousticNode(result.Zone, { 3.0f, 1.5f, 3.0f });
        const std::uint32_t after = FindAcousticNode(result.Zone, { 9.0f, 1.5f, 3.0f });
        EXPECT_NE(before, after) << share;
        for (const float off : { 0.004f, 0.02f, 0.1f, 0.3f })
        {
            EXPECT_EQ(FindAcousticNode(result.Zone, { wall - off, 1.1f, 2.9f }), before) << share << ' ' << off;
            EXPECT_EQ(FindAcousticNode(result.Zone, { wall + kThin + off, 1.1f, 2.9f }), after) << share << ' ' << off;
        }
    }
}

TEST(AcousticAir, WallWithOneFaceHasAirOnBothSides)
{
    // A single sheet across the middle of a hall, seen from the front on one side and the back on the other.
    constexpr float kLong = 300.0f, kWide = 300.0f, kTall = 300.0f, kSheet = 150.1f;
    Level level;
    AddShell(level, { kLong, kTall, kWide });
    const Vec3d low(kSheet, 0.0f, 0.0f), high(kSheet, kTall, kWide);
    const Vec3d top(kSheet, kTall, 0.0f), far(kSheet, 0.0f, kWide);
    level.Triangles.push_back({ low, far, high });
    level.Triangles.push_back({ low, high, top });
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult result = Bake(level, {}, &jobs);

    EXPECT_EQ(result.Zone.Nodes.size(), 2u);
    EXPECT_TRUE(result.Zone.Openings.empty());
    EXPECT_NE(FindAcousticNode(result.Zone, { kSheet - 1.0f, 20.0f, 37.0f }),
              FindAcousticNode(result.Zone, { kSheet + 1.0f, 20.0f, 37.0f }));
    const Answers answers = AskThroughout(result.Zone, [&](const Vec3d& place)
                                          { return std::max(level.DepthInSolid(place), -std::abs(place.X - kSheet)); });
    EXPECT_EQ(answers.AirCalledSolid, 0u);
    EXPECT_EQ(answers.SolidCalledAir, 0u);
}

TEST(AcousticAir, SolidsThatOverlapOrHaveNoSizeChangeNothing)
{
    Level level = TwoRooms(std::array{ kDoor });
    level.AddSolid({ kRoom - 0.05f, 0.0f, 0.0f }, { kRoom + 0.1f, kHeight, 1.7f });  // into the wall between
    level.AddSolid({ kRoom, 0.0f, 4.0f }, { kRoom + kWall, kHeight, 5.0f });         // the same as part of it
    level.AddSolid({ -kWall, -0.1f, -kWall }, { 3.0f, 0.0f, 3.0f });                 // inside the floor
    const Vec3d point(3.0f, 1.0f, 3.0f);
    level.Triangles.push_back({ point, point, point });
    level.Triangles.push_back({ point, point + Vec3d(1.0f, 0.0f, 0.0f), point + Vec3d(2.0f, 0.0f, 0.0f) });
    const AcousticBakeResult result = Bake(level);
    EXPECT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    EXPECT_NEAR(result.Zone.Openings.front().Area, 2.1f, 0.3f);
    const Answers answers = AskThroughout(result.Zone, [&](const Vec3d& place) { return level.DepthInSolid(place); });
    EXPECT_EQ(answers.AirCalledSolid, 0u);
    EXPECT_EQ(answers.SolidCalledAir, 0u);
}

TEST(AcousticAir, EveryJoinIsBetweenTwoCells)
{
    const Level level = TwoRooms(std::array{ kDoor });
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    // The zone ends in the middle of the second room, so its last cells hold air.
    const Aabb3d zone({ -kWall, -kWall, -kWall }, { 9.0f, 2.0f, 4.0f });
    const DividedCells cells = DivideAroundSurfaces(level.Triangles, {}, zone, 0.4f, 1u << 20u, nullptr);
    const AirGraph graph = BuildAirGraph(cells, geometry, {}, nullptr);
    ASSERT_FALSE(graph.Joins.empty());
    EXPECT_EQ(std::ranges::count_if(graph.Joins, [&](const AirJoin& join)
                                    { return graph.Points[join.A].Cell == graph.Points[join.B].Cell; }), 0);
}
