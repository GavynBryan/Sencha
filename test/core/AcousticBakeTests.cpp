#include "../support/BoxTriangles.h"

#include <assets/cook/AcousticBake.h>
#include <jobs/JobSystem.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <spatial/acoustic/SolidSpans.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace
{
    constexpr float kCell = 0.4f;
    constexpr float kWall = 0.2f;

    // Closed boxes, as brushes are, and the space they stand in.
    struct Level
    {
        std::vector<Triangle3d> Triangles;

        void AddSolid(const Vec3d& min, const Vec3d& max) { AppendBox(Triangles, min, max, true); }

        void TurnAboutUp(float degrees)
        {
            const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees));
            for (Triangle3d& triangle : Triangles)
                triangle = { turn.RotateVector(triangle.V0), turn.RotateVector(triangle.V1),
                             turn.RotateVector(triangle.V2) };
        }

        [[nodiscard]] Aabb3d Bounds() const
        {
            Aabb3d bounds = Aabb3d::Empty();
            for (const Triangle3d& triangle : Triangles)
                bounds.ExpandToInclude(BoundsOf(triangle));
            return bounds;
        }
    };

    // A hole through a wall that stands across x, by where it is along z and y.
    struct Hole
    {
        float ZMin, ZMax, YMin, YMax;
    };

    constexpr Hole kDoor{ 2.5f, 3.5f, 0.0f, 2.1f };
    constexpr Hole kWindow{ 4.5f, 5.3f, 1.0f, 1.8f };
    constexpr float kRoom = 6.0f;
    constexpr float kHeight = 3.0f;

    // The wall from x to x + thickness, its holes in order along z and none over another.
    void AddWallWithHoles(Level& level, float x, float thickness, std::span<const Hole> holes)
    {
        float z = 0.0f;
        for (const Hole& hole : holes)
        {
            level.AddSolid({ x, 0.0f, z }, { x + thickness, kHeight, hole.ZMin });
            if (hole.YMin > 0.0f)
                level.AddSolid({ x, 0.0f, hole.ZMin }, { x + thickness, hole.YMin, hole.ZMax });
            level.AddSolid({ x, hole.YMax, hole.ZMin }, { x + thickness, kHeight, hole.ZMax });
            z = hole.ZMax;
        }
        level.AddSolid({ x, 0.0f, z }, { x + thickness, kHeight, kRoom });
    }

    // Floor, ceiling and four outer walls around the air from the origin to `size`.
    void AddShell(Level& level, const Vec3d& size)
    {
        const float x = size.X, y = size.Y, z = size.Z;
        level.AddSolid({ -kWall, -kWall, -kWall }, { x + kWall, 0.0f, z + kWall });
        level.AddSolid({ -kWall, y, -kWall }, { x + kWall, y + kWall, z + kWall });
        level.AddSolid({ -kWall, 0.0f, -kWall }, { 0.0f, y, z + kWall });
        level.AddSolid({ x, 0.0f, -kWall }, { x + kWall, y, z + kWall });
        level.AddSolid({ 0.0f, 0.0f, -kWall }, { x, y, 0.0f });
        level.AddSolid({ 0.0f, 0.0f, z }, { x, y, z + kWall });
    }

    // Two rooms six metres square, the wall between them starting at x = 6.
    Level TwoRooms(std::span<const Hole> holes, float thickness = kWall)
    {
        Level level;
        AddShell(level, { kRoom * 2.0f + thickness, kHeight, kRoom });
        AddWallWithHoles(level, kRoom, thickness, holes);
        return level;
    }

    AcousticBakeResult Bake(const Level& level, const Aabb3d& zone, const AcousticBakeParams& params = {},
                            JobSystem* jobs = nullptr)
    {
        TriangleBvh geometry;
        geometry.Build(level.Triangles);
        return BakeAcousticZone({ .Geometry = geometry,
                                  .OwnTriangleCount = static_cast<std::uint32_t>(level.Triangles.size()),
                                  .Materials = {},
                                  .Zone = zone },
                                params, jobs);
    }

    AcousticBakeResult Bake(const Level& level, const AcousticBakeParams& params = {}, JobSystem* jobs = nullptr)
    {
        return Bake(level, level.Bounds(), params, jobs);
    }

    template <typename T>
    bool SameBytes(const std::vector<T>& a, const std::vector<T>& b)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0;
    }

    void ExpectSameZone(const AcousticZone& a, const AcousticZone& b)
    {
        EXPECT_TRUE(SameBytes(a.Cells.Cells, b.Cells.Cells));
        EXPECT_TRUE(SameBytes(a.Cells.FirstAirPoint, b.Cells.FirstAirPoint));
        EXPECT_TRUE(SameBytes(a.Cells.AirPoints, b.Cells.AirPoints));
        EXPECT_TRUE(SameBytes(a.Nodes, b.Nodes));
        EXPECT_TRUE(SameBytes(a.Openings, b.Openings));
        EXPECT_TRUE(std::ranges::equal(std::as_bytes(a.Surfaces.Triangles()), std::as_bytes(b.Surfaces.Triangles())));
    }

    std::vector<SolidSpan> SolidsBetween(const AcousticZone& zone, const Vec3d& from, const Vec3d& to)
    {
        std::vector<SolidCrossing> crossings;
        AppendSolidCrossings(zone, from, to, crossings);
        return PairSolidCrossings(crossings);
    }

    float FacingShare(const AcousticOpening& opening, const Vec3d& direction)
    {
        return std::abs(opening.Frame.Normal.Dot(direction));
    }
}

TEST(AcousticBake, TwoRoomsMeetAtTheirDoorway)
{
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kDoor }));

    ASSERT_EQ(result.Status, AcousticBakeStatus::Baked);
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    const std::uint32_t first = FindAcousticNode(result.Zone, { 1.0f, 1.5f, 1.0f });
    const std::uint32_t second = FindAcousticNode(result.Zone, { 11.0f, 1.5f, 5.0f });
    EXPECT_NE(first, second);

    const AcousticOpening& door = result.Zone.Openings.front();
    EXPECT_EQ(std::set({ door.NodeA, door.NodeB }), std::set({ first, second }));
    EXPECT_NEAR(door.Area, 2.1f, 0.3f);
    EXPECT_NEAR(door.Frame.HalfExtents.X, 0.5f, 0.1f);
    EXPECT_NEAR(door.Frame.HalfExtents.Y, 1.05f, 0.1f);
    EXPECT_LT(Vec3d::Distance(door.Frame.Origin, { 6.1f, 1.05f, 3.0f }), 0.1f);
    EXPECT_NEAR(door.Depth, kWall, 0.05f);
    EXPECT_GT(FacingShare(door, Vec3d::Right()), 0.999f);
    const Vec3d intoB = result.Zone.Nodes[door.NodeB].Centre - result.Zone.Nodes[door.NodeA].Centre;
    EXPECT_GT(door.Frame.Normal.Dot(intoB), 0.0f);
}

TEST(AcousticBake, ThinWallInsideACellPartsNodesAtTheWall)
{
    // Cells start at -0.2, so this wall is in the middle of the one from 5.8 to 6.2.
    constexpr float kThin = 0.05f;
    const AcousticBakeResult result = Bake(TwoRooms({}, kThin));
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    const std::uint32_t near = FindAcousticNode(result.Zone, { 3.0f, 1.5f, 3.0f });
    const std::uint32_t far = FindAcousticNode(result.Zone, { 9.0f, 1.5f, 3.0f });
    ASSERT_NE(near, far);

    for (const float y : { 0.05f, 0.9f, 1.5f, 2.95f })
        for (const float z : { 0.03f, 2.2f, 3.0f, 5.9f })
            for (int step = 0; step <= 100; ++step)
            {
                const float x = 5.75f + static_cast<float>(step) * 0.00501f;
                const std::uint32_t expected = x < kRoom ? near : x > kRoom + kThin ? far : kNoAcousticNode;
                EXPECT_EQ(FindAcousticNode(result.Zone, { x, y, z }), expected) << x << ' ' << y << ' ' << z;
            }
}

TEST(AcousticBake, ShutRoomHasNoOpening)
{
    const AcousticBakeResult result = Bake(TwoRooms({}));
    EXPECT_EQ(result.Zone.Nodes.size(), 2u);
    EXPECT_TRUE(result.Zone.Openings.empty());
}

TEST(AcousticBake, SealedSpaceIsANodeOnlyWhenSomebodyCouldStandInIt)
{
    // Rooms cut off from all else by walls: half a cubic metre inside one, and just over two in the other.
    for (const auto& [inside, isNode] : { std::pair(0.8f, false), std::pair(1.3f, true) })
    {
        Level level;
        AddShell(level, { inside, inside, inside });
        const AcousticBakeResult result = Bake(level);
        const Vec3d middle(inside * 0.5f, inside * 0.5f, inside * 0.5f);
        EXPECT_EQ(FindAcousticNode(result.Zone, middle) != kNoAcousticNode, isNode) << inside;
        EXPECT_EQ(result.Zone.Nodes.size(), isNode ? 1u : 0u) << inside;
    }
}

TEST(AcousticBake, WindowBesideADoorIsAnotherOpening)
{
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kDoor, kWindow }));
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 2u);
    std::vector<AcousticOpening> openings = result.Zone.Openings;
    std::ranges::sort(openings, {}, &AcousticOpening::Area);
    EXPECT_NEAR(openings[0].Area, 0.64f, 0.1f);
    EXPECT_LT(Vec3d::Distance(openings[0].Frame.Origin, { 6.1f, 1.4f, 4.9f }), 0.1f);
    EXPECT_NEAR(openings[1].Area, 2.1f, 0.3f);
    EXPECT_LT(Vec3d::Distance(openings[1].Frame.Origin, { 6.1f, 1.05f, 3.0f }), 0.1f);
}

TEST(AcousticBake, TurnedWallsMeetAsStraightOnesDo)
{
    constexpr float kTurn = 30.0f;
    Level level = TwoRooms(std::array{ kDoor });
    level.TurnAboutUp(kTurn);
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(kTurn));
    const AcousticBakeResult result = Bake(level);

    EXPECT_NE(FindAcousticNode(result.Zone, turn.RotateVector({ 1.0f, 1.5f, 1.0f })),
              FindAcousticNode(result.Zone, turn.RotateVector({ 11.0f, 1.5f, 5.0f })));
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    const AcousticOpening& door = result.Zone.Openings.front();
    EXPECT_NEAR(door.Area, 2.1f, 0.3f);
    EXPECT_LT(Vec3d::Distance(door.Frame.Origin, turn.RotateVector({ 6.1f, 1.05f, 3.0f })), 0.1f);
    EXPECT_GT(FacingShare(door, turn.RotateVector(Vec3d::Right())), 0.999f);
}

TEST(AcousticBake, DoorwayInAThickWallIsStillOneOpening)
{
    constexpr float kThick = 1.0f;
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kDoor }, kThick));
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    EXPECT_NEAR(result.Zone.Openings.front().Area, 2.1f, 0.3f);
}

TEST(AcousticBake, HatchJoinsTheRoomsAboveAndBelow)
{
    constexpr float kStorey = 3.0f;
    Level level;
    AddShell(level, { kRoom, kStorey * 2.0f + kWall, kRoom });
    const float under = kStorey, over = kStorey + kWall;
    level.AddSolid({ 0.0f, under, 0.0f }, { 2.0f, over, kRoom });
    level.AddSolid({ 3.2f, under, 0.0f }, { kRoom, over, kRoom });
    level.AddSolid({ 2.0f, under, 0.0f }, { 3.2f, over, 2.5f });
    level.AddSolid({ 2.0f, under, 3.7f }, { 3.2f, over, kRoom });
    const AcousticBakeResult result = Bake(level);
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    const AcousticOpening& hatch = result.Zone.Openings.front();
    EXPECT_GT(FacingShare(hatch, Vec3d::Up()), 0.999f);
    EXPECT_NEAR(hatch.Area, 1.44f, 0.25f);
    EXPECT_LT(Vec3d::Distance(hatch.Frame.Origin, { 2.6f, 3.1f, 3.1f }), 0.1f);
}

TEST(AcousticBake, FurnitureLeavesRoomsWhole)
{
    // Three rooms by three, a doorway between each two that share a wall, and every room full of
    // things to hide behind.
    constexpr int kSide = 3;
    constexpr float kPitch = kRoom + kWall;
    constexpr float kAll = kPitch * kSide - kWall;
    Level level;
    AddShell(level, { kAll, kHeight, kAll });
    for (int across = 1; across < kSide; ++across)
    {
        const float wall = static_cast<float>(across) * kPitch - kWall;
        for (int along = 0; along < kSide; ++along)
        {
            const float at = static_cast<float>(along) * kPitch;
            const float door = at + 1.5f + static_cast<float>(along);
            const float end = along + 1 < kSide ? at + kPitch : kAll;
            level.AddSolid({ wall, 0.0f, at }, { wall + kWall, kHeight, door });
            level.AddSolid({ wall, 2.1f, door }, { wall + kWall, kHeight, door + 1.0f });
            level.AddSolid({ wall, 0.0f, door + 1.0f }, { wall + kWall, kHeight, end });
            level.AddSolid({ at, 0.0f, wall }, { door, kHeight, wall + kWall });
            level.AddSolid({ door, 2.1f, wall }, { door + 1.0f, kHeight, wall + kWall });
            level.AddSolid({ door + 1.0f, 0.0f, wall }, { end, kHeight, wall + kWall });
        }
    }
    for (int x = 0; x < kSide; ++x)
        for (int z = 0; z < kSide; ++z)
        {
            const Vec3d corner(static_cast<float>(x) * kPitch, 0.0f, static_cast<float>(z) * kPitch);
            const auto add = [&](const Vec3d& min, const Vec3d& max) { level.AddSolid(corner + min, corner + max); };
            add({ 3.6f, 0.72f, 3.9f }, { 5.2f, 0.77f, 4.8f });  // a table and its legs
            for (const float legX : { 3.65f, 5.1f })
                for (const float legZ : { 3.95f, 4.7f })
                    add({ legX, 0.0f, legZ }, { legX + 0.05f, 0.72f, legZ + 0.05f });
            for (int shelf = 0; shelf < 6; ++shelf)             // shelves with a back and sides
                add({ 0.3f, 0.35f * static_cast<float>(shelf), 5.6f },
                    { 1.2f, 0.35f * static_cast<float>(shelf) + 0.03f, 5.95f });
            add({ 0.27f, 0.0f, 5.6f }, { 0.3f, 1.8f, 6.0f });
            add({ 1.2f, 0.0f, 5.6f }, { 1.23f, 1.8f, 6.0f });
            add({ 0.3f, 0.0f, 5.95f }, { 1.2f, 1.8f, 6.0f });
            add({ 1.0f, 0.0f, 3.0f }, { 2.0f, 1.0f, 4.0f });    // crates a gap apart
            add({ 2.1f, 0.0f, 3.1f }, { 3.0f, 0.9f, 4.0f });
            add({ 1.3f, 1.0f, 3.2f }, { 2.1f, 1.8f, 3.9f });
        }
    level.TurnAboutUp(12.0f);

    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult result = Bake(level, {}, &jobs);
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(12.0f));
    std::set<std::uint32_t> rooms;
    for (int x = 0; x < kSide; ++x)
        for (int z = 0; z < kSide; ++z)
        {
            const Vec3d corner(static_cast<float>(x) * kPitch, 0.0f, static_cast<float>(z) * kPitch);
            const std::uint32_t node = FindAcousticNode(result.Zone, turn.RotateVector(corner + Vec3d(3.0f, 1.5f, 1.0f)));
            EXPECT_EQ(node, FindAcousticNode(result.Zone, turn.RotateVector(corner + Vec3d(4.4f, 0.3f, 4.4f))));
            rooms.insert(node);
        }
    EXPECT_EQ(rooms.size(), 9u);
    // The four corners the turned building leaves outside it are nodes too, and open onto nothing.
    EXPECT_EQ(result.Zone.Nodes.size(), 13u);
    EXPECT_EQ(result.Zone.Openings.size(), 12u);
    for (const AcousticOpening& opening : result.Zone.Openings)
        EXPECT_NEAR(opening.Area, 2.1f, 0.35f);
}

TEST(AcousticBake, SpaceWithNothingInItIsOneNode)
{
    const AcousticBakeResult result = Bake(Level{}, Aabb3d({ 0.0f, 0.0f, 0.0f }, { 50.0f, 20.0f, 70.0f }));
    ASSERT_EQ(result.Zone.Nodes.size(), 1u);
    EXPECT_EQ(FindAcousticNode(result.Zone, { 25.0f, 10.0f, 69.0f }), 0u);
    EXPECT_EQ(FindAcousticNode(result.Zone, { 25.0f, 10.0f, 71.0f }), kNoAcousticNode);
    EXPECT_EQ(Bake(Level{}, Aabb3d::Empty()).NodeCount, 0u);
}

TEST(AcousticBake, BendInACorridorPartsIt)
{
    // Two legs three metres wide and fifteen long that meet in a square corner.
    constexpr float kLong = 15.0f;
    constexpr float kWide = 3.0f;
    Level level;
    AddShell(level, { kLong, kHeight, kLong });
    level.AddSolid({ 0.0f, 0.0f, kWide }, { kLong - kWide, kHeight, kLong });
    const AcousticBakeResult result = Bake(level);

    EXPECT_NE(FindAcousticNode(result.Zone, { 1.0f, 1.5f, 1.5f }), FindAcousticNode(result.Zone, { 13.5f, 1.5f, 14.0f }));
    EXPECT_LE(result.Zone.Nodes.size(), 3u);
    EXPECT_EQ(result.Zone.Openings.size(), result.Zone.Nodes.size() - 1);
    for (const AcousticOpening& opening : result.Zone.Openings)
        EXPECT_NEAR(opening.Area, kWide * kHeight, 1.5f);
}

TEST(AcousticBake, PillarsLeaveAHallWhole)
{
    constexpr float kHall = 30.0f;
    constexpr float kTall = 6.0f;
    Level level;
    AddShell(level, { kHall, kTall, kHall });
    for (float x = 4.5f; x < kHall - 1.0f; x += 6.0f)
        for (float z = 4.5f; z < kHall - 1.0f; z += 6.0f)
            level.AddSolid({ x, 0.0f, z }, { x + 1.0f, kTall, z + 1.0f });
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult result = Bake(level, {}, &jobs);
    EXPECT_EQ(result.Zone.Nodes.size(), 1u);
}

TEST(AcousticBake, OpenGroundIsOneNode)
{
    // Hills a metre and a half high, every hundred metres.
    constexpr int kQuads = 100;
    constexpr float kQuad = 4.0f;
    const auto ground = [](int x, int z)
    {
        const auto wx = static_cast<float>(x) * kQuad, wz = static_cast<float>(z) * kQuad;
        return Vec3d(wx, 1.5f * std::sin(wx * 0.0628f) * std::cos(wz * 0.0628f), wz);
    };
    Level level;
    for (int x = 0; x < kQuads; ++x)
        for (int z = 0; z < kQuads; ++z)
        {
            level.Triangles.push_back({ ground(x, z), ground(x, z + 1), ground(x + 1, z + 1) });
            level.Triangles.push_back({ ground(x, z), ground(x + 1, z + 1), ground(x + 1, z) });
        }
    Aabb3d zone = level.Bounds();
    zone.Max.Y = 40.0f;
    const AcousticBakeResult result = Bake(level, zone);
    EXPECT_EQ(result.Zone.Nodes.size(), 1u);
    EXPECT_FLOAT_EQ(result.SmallestCell, kCell);
}

TEST(AcousticBake, TwoKilometresOfGroundKeepSmallCellsAtTheBuildings)
{
    constexpr float kHalf = 1000.0f;
    Level level;
    level.AddSolid({ -kHalf, -1.0f, -kHalf }, { kHalf, 0.0f, kHalf });
    const std::array corners = { Vec3d(-700.0f, 0.0f, -300.0f), Vec3d(15.3f, 0.0f, 20.7f), Vec3d(640.0f, 0.0f, 811.0f) };
    for (const Vec3d& corner : corners)
    {
        Level building = TwoRooms(std::array{ kDoor });
        // A doorway to the outside, cut in place of the first outer wall.
        building.Triangles.erase(building.Triangles.begin() + 24, building.Triangles.begin() + 36);
        AddWallWithHoles(building, -kWall, kWall, std::array{ kDoor });
        for (const Triangle3d& triangle : building.Triangles)
            level.Triangles.push_back({ triangle.V0 + corner, triangle.V1 + corner, triangle.V2 + corner });
    }
    Aabb3d zone = level.Bounds();
    zone.Max.Y = 60.0f;

    const AcousticBakeParams params;
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult result = Bake(level, zone, params, &jobs);
    ASSERT_EQ(result.Status, AcousticBakeStatus::Baked);
    EXPECT_LT(result.CellCount, params.MaxCells);
    EXPECT_FLOAT_EQ(result.SmallestCell, kCell);
    // Outdoors, and two rooms in each building.
    EXPECT_EQ(result.Zone.Nodes.size(), 7u);
    EXPECT_EQ(result.Zone.Openings.size(), 6u);
}

TEST(AcousticBake, CellsGrowOnceTheirLimitIsPassed)
{
    const Level level = TwoRooms(std::array{ kDoor });
    const AcousticBakeResult free = Bake(level);
    AcousticBakeParams params;
    params.MaxCells = free.CellCount;
    const AcousticBakeResult atLimit = Bake(level, params);
    EXPECT_EQ(atLimit.CellCount, free.CellCount);
    EXPECT_FLOAT_EQ(atLimit.SmallestCell, kCell);

    --params.MaxCells;
    const AcousticBakeResult past = Bake(level, params);
    EXPECT_EQ(past.Status, AcousticBakeStatus::Baked);
    EXPECT_LE(past.CellCount, params.MaxCells);
    EXPECT_FLOAT_EQ(past.SmallestCell, kCell * 2.0f);
}

TEST(AcousticBake, FailsWithTheCountPastTheNodeLimit)
{
    EXPECT_EQ(AcousticBakeParams{}.MaxNodes, 8192u);
    const Level level = TwoRooms(std::array{ kDoor });
    AcousticBakeParams params;
    params.MaxNodes = 2;
    EXPECT_EQ(Bake(level, params).Status, AcousticBakeStatus::Baked);

    params.MaxNodes = 1;
    const AcousticBakeResult past = Bake(level, params);
    EXPECT_EQ(past.Status, AcousticBakeStatus::TooManyNodes);
    EXPECT_EQ(past.NodeCount, 2u);
    EXPECT_TRUE(past.Zone.Nodes.empty());
}

TEST(AcousticBake, WorkersAndRepeatsChangeNothing)
{
    Level level = TwoRooms(std::array{ kDoor, kWindow });
    level.TurnAboutUp(17.0f);
    const AcousticBakeResult serial = Bake(level);
    const AcousticBakeResult again = Bake(level);
    JobSystem jobs(4);
    const AcousticBakeResult parallel = Bake(level, {}, &jobs);
    ASSERT_FALSE(serial.Zone.Openings.empty());
    ExpectSameZone(serial.Zone, again.Zone);
    ExpectSameZone(serial.Zone, parallel.Zone);
}

TEST(AcousticBake, ALineLosesWhatItsWallsStop)
{
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kDoor }));
    const AcousticZone& zone = result.Zone;
    const Vec3d outside(-3.0f, 1.0f, 1.0f);
    const Vec3d inFirst(3.0f, 1.0f, 1.0f);
    const Vec3d inSecond(9.0f, 1.0f, 1.0f);

    const std::vector<SolidSpan> one = SolidsBetween(zone, inFirst, inSecond);
    ASSERT_EQ(one.size(), 1u);
    EXPECT_NEAR(one[0].Enter, 3.0f, 1e-3f);
    EXPECT_NEAR(one[0].Leave, 3.2f, 1e-3f);
    const std::vector<SolidSpan> two = SolidsBetween(zone, outside, inSecond);
    EXPECT_EQ(two.size(), 2u);
    const std::vector<SolidSpan> none = SolidsBetween(zone, { 3.0f, 1.0f, 3.0f }, { 9.0f, 1.0f, 3.0f });
    EXPECT_TRUE(none.empty());

    const std::array losses = { SolidLoss{ .DecibelsPerSolid = 10.0f, .DecibelsPerMetre = 20.0f } };
    EXPECT_NEAR(SolidLossDecibels(one, losses), 14.0f, 0.01f);
    EXPECT_NEAR(SolidLossDecibels(two, losses), 28.0f, 0.01f);
    EXPECT_FLOAT_EQ(SolidLossDecibels(none, losses), 0.0f);
}

TEST(AcousticBake, NeighbourZonesWallsPartNodesAndAreNotCountedAsItsOwn)
{
    // The dividing wall belongs to the zone next door.
    Level level;
    AddShell(level, { kRoom * 2.0f + kWall, kHeight, kRoom });
    const auto own = static_cast<std::uint32_t>(level.Triangles.size());
    AddWallWithHoles(level, kRoom, kWall, {});
    const std::vector<std::uint16_t> materials(own, 3);
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    const AcousticBakeResult result = BakeAcousticZone(
        { .Geometry = geometry, .OwnTriangleCount = own, .Materials = materials, .Zone = level.Bounds() }, {});

    EXPECT_NE(FindAcousticNode(result.Zone, { 3.0f, 1.0f, 1.0f }), FindAcousticNode(result.Zone, { 9.0f, 1.0f, 1.0f }));
    EXPECT_TRUE(SolidsBetween(result.Zone, { 3.0f, 1.0f, 1.0f }, { 9.0f, 1.0f, 1.0f }).empty());
    const std::vector<SolidSpan> outer = SolidsBetween(result.Zone, { -3.0f, 1.0f, 1.0f }, { 3.0f, 1.0f, 1.0f });
    ASSERT_EQ(outer.size(), 1u);
    EXPECT_EQ(outer[0].Material, 3u);
}

TEST(SolidSpans, OverlappingAndTouchingSolidsCountOnce)
{
    std::vector<SolidCrossing> overlapping = { { 1.0f, 0, true }, { 2.0f, 1, true }, { 3.0f, 0, false }, { 4.0f, 1, false } };
    const std::vector<SolidSpan> joined = PairSolidCrossings(overlapping);
    ASSERT_EQ(joined.size(), 1u);
    EXPECT_FLOAT_EQ(joined[0].Leave - joined[0].Enter, 3.0f);

    std::vector<SolidCrossing> touching = { { 1.0f, 0, true }, { 2.0f, 0, false }, { 2.0f, 0, true }, { 3.0f, 0, false } };
    EXPECT_EQ(PairSolidCrossings(touching).size(), 1u);
    std::vector<SolidCrossing> lined = { { 1.0f, 0, true }, { 2.0f, 0, false }, { 2.0f, 5, true }, { 3.0f, 5, false } };
    EXPECT_EQ(PairSolidCrossings(lined).size(), 2u);
}

TEST(SolidSpans, SurfaceWithNoFarSideIsASolidOfNoThickness)
{
    std::vector<SolidCrossing> sheetThenWall = { { 1.0f, 0, true }, { 5.0f, 2, true }, { 6.0f, 2, false } };
    const std::vector<SolidSpan> spans = PairSolidCrossings(sheetThenWall);
    ASSERT_EQ(spans.size(), 2u);
    EXPECT_FLOAT_EQ(spans[0].Leave - spans[0].Enter, 0.0f);
    EXPECT_FLOAT_EQ(spans[1].Leave - spans[1].Enter, 1.0f);
}
