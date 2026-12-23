#include "../support/AcousticBaking.h"

#include <assets/cook/AcousticBake.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <jobs/JobSystem.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/SolidSpans.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace WalledRooms;

namespace
{
    constexpr float kCell = 0.4f;

    template <typename T>
    bool SameBytes(const std::vector<T>& a, const std::vector<T>& b)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0;
    }

    void ExpectSameZone(const AcousticZone& a, const AcousticZone& b)
    {
        EXPECT_EQ(a.Cells.Lattice.Zone.Min, b.Cells.Lattice.Zone.Min);
        EXPECT_EQ(a.Cells.Lattice.Zone.Max, b.Cells.Lattice.Zone.Max);
        EXPECT_EQ(a.Cells.Lattice.Step, b.Cells.Lattice.Step);
        EXPECT_EQ(a.Cells.Lattice.Levels, b.Cells.Lattice.Levels);
        EXPECT_EQ(a.OwnSurfaceCount, b.OwnSurfaceCount);
        EXPECT_EQ(a.SurfaceMaterials, b.SurfaceMaterials);
        EXPECT_TRUE(SameBytes(a.Cells.Cells, b.Cells.Cells));
        EXPECT_TRUE(SameBytes(a.Cells.FirstAirPoint, b.Cells.FirstAirPoint));
        EXPECT_TRUE(SameBytes(a.Cells.AirPoints, b.Cells.AirPoints));
        EXPECT_TRUE(SameBytes(a.Nodes, b.Nodes));
        EXPECT_TRUE(SameBytes(a.Openings, b.Openings));
        EXPECT_TRUE(std::ranges::equal(std::as_bytes(a.Surfaces.Triangles()), std::as_bytes(b.Surfaces.Triangles())));
    }

    std::vector<SolidSpan> SolidsBetween(const AcousticZone& zone, const Vec3d& from, const Vec3d& to,
                                         std::span<const GameplayTagId> surfaceTags = {})
    {
        SolidLine line;
        AppendSolidCrossings(zone, surfaceTags, from, to, line);
        PairSolidCrossings(line);
        return line.Spans;
    }

    constexpr float kHallWall = 0.25f;

    // A hall 12 m along x and an arm 3 m wide off the side of its far end, joined by a hole in the wall
    // between them.
    Level HallWithAnArm(float width, float height, float centre)
    {
        constexpr float kThick = kHallWall;
        const float left = centre - width * 0.5f;
        const float right = centre + width * 0.5f;
        Level level;
        level.AddSolid({ -kThick, -kThick, -kThick }, { 12.25f, 0.0f, 3.25f });
        level.AddSolid({ 8.75f, -kThick, -9.25f }, { 12.25f, 0.0f, 0.0f });
        level.AddSolid({ -kThick, 3.0f, -kThick }, { 12.25f, 3.25f, 3.25f });
        level.AddSolid({ 8.75f, 3.0f, -9.25f }, { 12.25f, 3.25f, 0.0f });
        level.AddSolid({ -kThick, 0.0f, 3.0f }, { 12.25f, 3.0f, 3.25f });
        level.AddSolid({ -kThick, 0.0f, -kThick }, { 0.0f, 3.0f, 3.0f });
        level.AddSolid({ 12.0f, 0.0f, -9.25f }, { 12.25f, 3.0f, 3.0f });
        level.AddSolid({ 0.0f, 0.0f, -kThick }, { left, 3.0f, 0.0f });
        level.AddSolid({ right, 0.0f, -kThick }, { 12.0f, 3.0f, 0.0f });
        level.AddSolid({ left, height, -kThick }, { right, 3.0f, 0.0f });
        level.AddSolid({ 8.75f, 0.0f, -9.25f }, { 9.0f, 3.0f, -kThick });
        level.AddSolid({ 9.0f, 0.0f, -9.25f }, { 12.0f, 3.0f, -9.0f });
        return level;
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

TEST(AcousticBake, TwoWindowsCloseTogetherAreEachCountedOnce)
{
    // Turned, the cells along a wall reach past a window's edge towards the next.
    constexpr float kWide = 0.8f, kLow = 1.0f, kHigh = 1.8f;
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    for (const float turned : { 0.0f, 30.0f, 45.0f })
        for (const float start : { 1.0f, 1.3f })
            for (const float between : { 0.45f, 0.6f, 0.75f })
            {
                const float next = start + kWide + between;
                const std::array windows = { Hole{ start, start + kWide, kLow, kHigh },
                                             Hole{ next, next + kWide, kLow, kHigh } };
                Level level = TwoRooms(windows);
                level.TurnAboutUp(turned);
                const AcousticBakeResult result = Bake(level, {}, &jobs);
                float area = 0.0f;
                for (const AcousticOpening& opening : result.Zone.Openings)
                    area += opening.Area;
                EXPECT_NEAR(area, 2.0f * kWide * (kHigh - kLow), 0.2f) << turned << ' ' << start << ' ' << between;
            }
}

TEST(AcousticBake, FrameHoldsEveryPartThatIsOpen)
{
    for (const float turned : { 0.0f, 30.0f })
        for (const Hole& hole : { kDoor, kWindow })
        {
            Level level = TwoRooms(std::array{ hole });
            level.TurnAboutUp(turned);
            const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(turned));
            const AcousticBakeResult result = Bake(level);
            ASSERT_EQ(result.Zone.Openings.size(), 1u);
            const ApertureFrame& frame = result.Zone.Openings.front().Frame;
            for (const float y : { hole.YMin, hole.YMax })
                for (const float z : { hole.ZMin, hole.ZMax })
                {
                    const Vec3d out = turn.RotateVector({ kRoom + kWall * 0.5f, y, z }) - frame.Origin;
                    // The lines that measure it are less than this far apart.
                    constexpr float kBetweenLines = 0.13f;
                    EXPECT_LE(std::abs(out.Dot(frame.Right)), frame.HalfExtents.X + kBetweenLines);
                    EXPECT_LE(std::abs(out.Dot(frame.Up)), frame.HalfExtents.Y + kBetweenLines);
                }
        }
}

TEST(AcousticBake, WallWithOneFaceIsAnOpeningOfNoDepth)
{
    Level level;
    AddShell(level, { kRoom * 2.0f, kHeight, kRoom });
    const auto addSheet = [&](float zMin, float zMax, float yMin, float yMax)
    {
        const Vec3d low(kRoom, yMin, zMin), high(kRoom, yMax, zMax);
        level.Triangles.push_back({ low, { kRoom, yMin, zMax }, high });
        level.Triangles.push_back({ low, high, { kRoom, yMax, zMin } });
    };
    addSheet(0.0f, kDoor.ZMin, 0.0f, kHeight);
    addSheet(kDoor.ZMin, kDoor.ZMax, kDoor.YMax, kHeight);
    addSheet(kDoor.ZMax, kRoom, 0.0f, kHeight);
    const AcousticBakeResult result = Bake(level);
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    EXPECT_FLOAT_EQ(result.Zone.Openings.front().Depth, 0.0f);
    EXPECT_NEAR(result.Zone.Openings.front().Area, 2.1f, 0.3f);
    EXPECT_NEAR(result.Zone.Openings.front().Frame.Origin.X, kRoom, 0.02f);
}

TEST(AcousticBake, SlitTooNarrowToMeasureIsCountedAndJoinsNothing)
{
    constexpr Hole kSlit{ 2.68f, 2.70f, 0.0f, 2.9f };
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kSlit }));
    EXPECT_EQ(result.Zone.Nodes.size(), 2u);
    EXPECT_TRUE(result.Zone.Openings.empty());
    EXPECT_EQ(result.GapsLeftOut, 1u);
}

TEST(AcousticBake, CentreOfANodeIsInItsAir)
{
    // A room around a block, whose middle is inside the block.
    Level level;
    AddShell(level, { 12.0f, kHeight, 12.0f });
    level.AddSolid({ 4.0f, 0.0f, 4.0f }, { 8.0f, kHeight, 8.0f });
    JobSystem jobs(JobSystem::DefaultWorkerCount());
    const AcousticBakeResult ring = Bake(level, {}, &jobs);
    const AcousticBakeResult furnished = Bake(FurnishedRooms(), {}, &jobs);
    for (const AcousticZone* zone : { &ring.Zone, &furnished.Zone })
        for (std::uint32_t node = 0; node < zone->Nodes.size(); ++node)
            EXPECT_EQ(FindAcousticNode(*zone, zone->Nodes[node].Centre), node);
}

TEST(AcousticBake, DoorwayAtTheEndOfAHallIsOneOpeningInItsWall)
{
    // The air either side of these doorways is hardly wider than they are, so the nodes part in the
    // hall: aslant for a wide doorway, and round every side of a cap that comes out of a narrow one.
    const auto expectDoorway = [](float width, float height, float centre) {
        SCOPED_TRACE(testing::Message() << width << " by " << height << " at " << centre);
        const AcousticZone zone = Bake(HallWithAnArm(width, height, centre)).Zone;
        ASSERT_EQ(zone.Openings.size(), 1u);
        const AcousticOpening& door = zone.Openings.front();
        EXPECT_EQ(std::set({ door.NodeA, door.NodeB }), std::set({ FindAcousticNode(zone, { 3.0f, 1.5f, 1.5f }),
                                                                   FindAcousticNode(zone, { 10.5f, 1.5f, -6.0f }) }));
        EXPECT_LT(Vec3d::Distance(door.Frame.Origin, { centre, height * 0.5f, -kHallWall * 0.5f }), 0.1f);
        EXPECT_GT(FacingShare(door, Vec3d::Backward()), 0.999f);
        EXPECT_NEAR(door.Area, width * height, width * height * 0.1f);
        EXPECT_NEAR(door.Depth, kHallWall, 0.05f);
    };
    expectDoorway(2.6f, 2.4f, 10.5f);
    expectDoorway(2.8f, 2.1f, 10.5f);
    expectDoorway(1.0f, 2.1f, 10.5f);
    expectDoorway(1.0f, 2.4f, 10.5f);
    expectDoorway(1.8f, 2.7f, 10.0f);
}

TEST(AcousticBake, AHoleAsWideAsTheHallLeavesTheBendToPartIt)
{
    const AcousticZone zone = Bake(HallWithAnArm(2.6f, 2.7f, 10.5f)).Zone;
    ASSERT_EQ(zone.Openings.size(), 1u);
    const AcousticOpening& bend = zone.Openings.front();
    EXPECT_GT(FacingShare(bend, Vec3d::Right()), 0.999f);
    EXPECT_NEAR(bend.Area, 9.0f, 0.9f) << "the whole of the hall";
    EXPECT_EQ(bend.Depth, 0.0f) << "the arm's wall is not one it goes through";
}

TEST(AcousticBake, ShaftHangingIntoARoomIsMeasuredInsideItsOwnWalls)
{
    // A tall room, a loft over it, and a shaft that hangs from the loft's floor to near the ground. The
    // nodes part within the shaft, whose thin walls have the room's air on their other side.
    Level level;
    AddShell(level, { 14.0f, 18.0f, 14.0f });
    const auto ring = [&](float inX, float inZ, float outX, float outZ, float low, float high) {
        level.AddSolid({ 7.0f - outX, low, 7.0f - outZ }, { 7.0f - inX, high, 7.0f + outZ });
        level.AddSolid({ 7.0f + inX, low, 7.0f - outZ }, { 7.0f + outX, high, 7.0f + outZ });
        level.AddSolid({ 7.0f - inX, low, 7.0f - outZ }, { 7.0f + inX, high, 7.0f - inZ });
        level.AddSolid({ 7.0f - inX, low, 7.0f + inZ }, { 7.0f + inX, high, 7.0f + outZ });
    };
    ring(1.4f, 1.8f, 7.0f, 7.0f, 13.5f, 14.0f);
    ring(1.2f, 1.6f, 1.4f, 1.8f, 2.2f, 14.0f);

    const AcousticZone zone = Bake(level).Zone;
    ASSERT_EQ(zone.Openings.size(), 1u);
    const AcousticOpening& shaft = zone.Openings.front();
    EXPECT_NE(FindAcousticNode(zone, { 2.0f, 5.0f, 2.0f }), FindAcousticNode(zone, { 2.0f, 16.0f, 2.0f }));
    EXPECT_NEAR(shaft.Area, 2.4f * 3.2f, 0.8f);
    EXPECT_LT(std::abs(shaft.Frame.Origin.X - 7.0f), 0.1f);
    EXPECT_LT(std::abs(shaft.Frame.Origin.Z - 7.0f), 0.1f);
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

TEST(AcousticBake, ADoorDeepInAPassageMakesAnOpeningWhereItStands)
{
    for (const float thickness : { 1.5f, 4.0f })
        for (const float share : { 0.05f, 0.25f, 0.75f })
        {
            const float x = kRoom + thickness * share;
            const std::array door{ DoorAcrossX({ x, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
            const AcousticZone zone = BakeParted(TwoRooms(std::array{ kDoor }, thickness), door).Zone;
            const bool found = std::ranges::any_of(zone.Openings, [&](const AcousticOpening& opening)
                { return std::abs(opening.Frame.Origin.X - x) <= opening.Depth * 0.5f + 0.3f; });
            EXPECT_TRUE(found) << "a door " << x - kRoom << " m into " << thickness << " m of wall";
            for (const AcousticOpening& opening : zone.Openings)
                EXPECT_NEAR(opening.Area, 2.1f, 0.15f);
        }
}

TEST(AcousticBake, ADoorALittleSmallerThanItsPassageStillPartsIt)
{
    constexpr float kThick = 5.0f;
    for (const float into : { 2.94f, 3.72f })
    {
        const std::array door{ DoorAcrossX({ kRoom + into, 0.9f, 3.0f }, { 0.4f, 0.9f }) };
        const AcousticZone zone = BakeParted(TwoRooms(std::array{ kDoor }, kThick), door).Zone;
        EXPECT_TRUE(std::ranges::any_of(zone.Openings, [&](const AcousticOpening& opening)
            { return std::abs(opening.Frame.Origin.X - door[0].Origin.X) < 0.1f; })) << into;
    }
}

TEST(AcousticBake, ADoorThatReachesIntoTheWallsOfItsPassagePartsIt)
{
    constexpr float kAt = kRoom + 1.5f;
    for (const float into : { 0.2f, 0.45f, 0.6f })
    {
        const std::array door{ DoorAcrossX({ kAt, 1.05f, 3.0f }, { 0.5f + into, 1.05f + into }) };
        const AcousticZone zone = BakeParted(TwoRooms(std::array{ kDoor }, 4.0f), door).Zone;
        EXPECT_TRUE(std::ranges::any_of(zone.Openings, [](const AcousticOpening& opening)
            { return std::abs(opening.Frame.Origin.X - kAt) < 0.25f; })) << into;
    }
}

TEST(AcousticBake, AGateWithAPillarInItsMiddlePartsTheHall)
{
    Level hall;
    AddShell(hall, { 14.0f, kHeight, 6.0f });
    hall.AddSolid({ 6.8f, 0.0f, 2.8f }, { 7.2f, kHeight, 3.2f });
    const std::array gate{ DoorAcrossX({ 7.0f, kHeight * 0.5f, 3.0f }, { 3.0f, kHeight * 0.5f }) };
    const AcousticZone zone = BakeParted(hall, gate).Zone;
    EXPECT_NE(FindAcousticNode(zone, { 2.0f, 1.0f, 3.0f }), FindAcousticNode(zone, { 12.0f, 1.0f, 3.0f }));
}

TEST(AcousticBake, AGatePartsTheVaultedHallItShuts)
{
    constexpr float kHalfWide = 3.0f;
    constexpr float kSpring = 1.0f;
    constexpr int kSteps = 24;
    constexpr float kHigh = kSpring + kHalfWide;
    Level hall;
    AddShell(hall, { 14.0f, kHigh, kHalfWide * 2.0f });
    for (int i = 0; i < kSteps; ++i)
    {
        const float z = static_cast<float>(i) * kHalfWide * 2.0f / static_cast<float>(kSteps);
        const float nextZ = static_cast<float>(i + 1) * kHalfWide * 2.0f / static_cast<float>(kSteps);
        const float off = (z + nextZ) * 0.5f - kHalfWide;
        hall.AddSolid({ 0.0f, kSpring + std::sqrt(kHalfWide * kHalfWide - off * off), z }, { 14.0f, kHigh, nextZ });
    }
    const std::array gate{ DoorAcrossX({ 7.0f, kHigh * 0.5f, kHalfWide }, { kHalfWide, kHigh * 0.5f }) };
    const AcousticZone zone = BakeParted(hall, gate).Zone;
    EXPECT_NE(FindAcousticNode(zone, { 2.0f, 1.0f, kHalfWide }), FindAcousticNode(zone, { 12.0f, 1.0f, kHalfWide }));
}

TEST(AcousticBake, AShutGatePartsTheHallItCrosses)
{
    Level straight;
    AddShell(straight, { 14.0f, kHeight, 3.0f });
    const AcousticLattice lattice = Bake(straight).Zone.Cells.Lattice;
    const float middleOfCells = lattice.BoundsOf({ .X = 18 }).Center().X;
    for (const float x : { 7.0f, 7.13f, middleOfCells })
        for (const float turned : { 0.0f, 20.0f })
        {
            Level hall = straight;
            const std::size_t alone = Bake(hall).Zone.Openings.size();
            ApertureFrame gate = DoorAcrossX({ x, kHeight * 0.5f, 1.5f }, { 1.5f, kHeight * 0.5f });
            hall.TurnAboutUp(turned);
            const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(turned));
            gate.Origin = turn.RotateVector(gate.Origin);
            gate.Normal = turn.RotateVector(gate.Normal);
            gate.Right = turn.RotateVector(gate.Right);
            const AcousticZone zone = BakeParted(hall, std::array{ gate }).Zone;
            ASSERT_EQ(zone.Openings.size(), alone + 1) << x << " turned " << turned;
            const AcousticOpening& opening = zone.Openings.front();
            EXPECT_LT(std::abs(ApertureSignedDistance(gate, opening.Frame.Origin)), 0.01f);
            EXPECT_GT(std::abs(opening.Frame.Normal.Dot(gate.Normal)), 0.999f);
            EXPECT_EQ(FindAcousticNode(zone, opening.Frame.Origin - opening.Frame.Normal), opening.NodeA);
            EXPECT_EQ(FindAcousticNode(zone, opening.Frame.Origin + opening.Frame.Normal), opening.NodeB);
            EXPECT_NEAR(opening.Area, 3.0f * kHeight, 0.5f);
        }
}

TEST(AcousticBake, AGatePartsTheHallWhicheverWayItFaces)
{
    Level hall;
    AddShell(hall, { 14.0f, kHeight, 3.0f });
    ApertureFrame gate = DoorAcrossX({ 7.0f, kHeight * 0.5f, 1.5f }, { 1.5f, kHeight * 0.5f });
    gate.Normal = -gate.Normal;
    gate.Right = -gate.Right;
    const AcousticZone zone = BakeParted(hall, std::array{ gate }).Zone;
    ASSERT_EQ(zone.Openings.size(), 1u);
    const AcousticOpening& opening = zone.Openings.front();
    EXPECT_EQ(FindAcousticNode(zone, opening.Frame.Origin - opening.Frame.Normal), opening.NodeA);
    EXPECT_EQ(FindAcousticNode(zone, opening.Frame.Origin + opening.Frame.Normal), opening.NodeB);
}

TEST(AcousticBake, TheAirRightUpToAHighGateIsOnItsOwnSide)
{
    constexpr float kHigh = 8.0f;
    constexpr float kAt = 13.3f;
    Level hangar;
    AddShell(hangar, { 26.0f, kHigh, kHigh });
    const std::array gate{ DoorAcrossX({ kAt, kHigh * 0.5f, kHigh * 0.5f }, { kHigh * 0.5f, kHigh * 0.5f }) };
    const AcousticZone zone = BakeParted(hangar, gate).Zone;
    const std::uint32_t before = FindAcousticNode(zone, { 1.0f, 1.6f, 4.0f });
    const std::uint32_t past = FindAcousticNode(zone, { 25.0f, 1.6f, 4.0f });
    ASSERT_NE(before, past);
    for (const float z : { 1.0f, 3.0f, 4.1f, 6.0f })
    {
        EXPECT_EQ(FindAcousticNode(zone, { kAt - kCell, 1.6f, z }), before);
        EXPECT_EQ(FindAcousticNode(zone, { kAt + kCell, 1.6f, z }), past);
    }
}

TEST(AcousticBake, ADoorThatShutsNothingPartsNothing)
{
    const std::array inARoom{ DoorAcrossX({ 3.0f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    const Level rooms = TwoRooms(std::array{ kDoor });
    ExpectSameZone(BakeParted(rooms, inARoom).Zone, Bake(rooms).Zone);

    Level hall;
    AddShell(hall, { 14.0f, kHeight, 6.0f });
    const std::array screen{ DoorAcrossX({ 7.0f, 1.05f, 3.0f }, { 1.0f, 1.05f }) };
    EXPECT_EQ(BakeParted(hall, screen).NodeCount, 1u);
}

TEST(AcousticBake, ADoorPlacedAjarLeavesItsDoorwayAsItIs)
{
    for (const float thickness : { 0.2f, 0.6f })
    {
        const Level rooms = TwoRooms(std::array{ kDoor }, thickness);
        for (int degrees = 0; degrees <= 170; degrees += 10)
        {
            const float turned = ToRadians(static_cast<float>(degrees));
            const Vec3d alongLeaf(-std::sin(turned), 0.0f, std::cos(turned));
            ApertureFrame leaf;
            leaf.Origin = Vec3d(kRoom, 1.05f, 2.5f) + alongLeaf * 0.5f;
            leaf.Right = alongLeaf;
            leaf.Normal = leaf.Right.Cross(leaf.Up);
            leaf.HalfExtents = { 0.5f, 1.05f };
            const AcousticZone zone = BakeParted(rooms, std::array{ leaf }).Zone;
            ASSERT_EQ(zone.Openings.size(), 1u) << degrees;
            EXPECT_GT(std::abs(zone.Openings[0].Frame.Normal.X), 0.99f) << degrees << " degrees open";
            EXPECT_NEAR(zone.Openings[0].Area, 2.1f, 0.2f) << degrees << " degrees open";
        }
    }
}

TEST(AcousticBake, TwoLeavesTogetherPartThePassageTheyShut)
{
    constexpr float kAt = kRoom + 2.0f;
    const std::array leaves{ DoorAcrossX({ kAt, 1.05f, 2.75f }, { 0.25f, 1.05f }),
                             DoorAcrossX({ kAt, 1.05f, 3.25f }, { 0.25f, 1.05f }) };
    const auto isAtDoor = [](const AcousticOpening& opening) { return std::abs(opening.Frame.Origin.X - kAt) < 0.1f; };
    const Level rooms = TwoRooms(std::array{ kDoor }, 4.0f);
    EXPECT_TRUE(std::ranges::any_of(BakeParted(rooms, leaves).Zone.Openings, isAtDoor));
    EXPECT_FALSE(std::ranges::any_of(BakeParted(rooms, std::span(leaves).first(1)).Zone.Openings, isAtDoor))
        << "one leaf leaves half of it open";
}

TEST(AcousticBake, SlidingLeavesOnTwoTracksPartThePassageTheyShut)
{
    constexpr float kAt = kRoom + 1.5f;
    constexpr float kTracksApart = 0.3f;
    const std::array leaves{ DoorAcrossX({ kAt, 1.05f, 2.75f }, { 0.28f, 1.05f }),
                             DoorAcrossX({ kAt + kTracksApart, 1.05f, 3.25f }, { 0.28f, 1.05f }) };
    const AcousticZone zone = BakeParted(TwoRooms(std::array{ kDoor }, 4.0f), leaves).Zone;
    EXPECT_TRUE(std::ranges::any_of(zone.Openings, [](const AcousticOpening& opening)
        { return opening.Frame.Origin.X > kAt - 0.1f && opening.Frame.Origin.X < kAt + kTracksApart + 0.1f; }));
}

TEST(AcousticBake, GivesUpItsDoorsBeforeItsWalls)
{
    const Level rooms = TwoRooms(std::array{ kDoor }, 4.0f);
    const std::array door{ DoorAcrossX({ kRoom + 1.5f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    const AcousticBakeResult whole = Bake(rooms);
    const AcousticBakeResult parted = BakeParted(rooms, door);
    ASSERT_GT(parted.NodeCount, whole.NodeCount);
    ASSERT_EQ(parted.PartingsLeftOut, 0u);

    const AcousticBakeResult tooManyNodes = Bake(rooms, rooms.Bounds(), { .MaxNodes = whole.NodeCount }, nullptr, door);
    EXPECT_EQ(tooManyNodes.Status, AcousticBakeStatus::Baked);
    EXPECT_EQ(tooManyNodes.NodeCount, whole.NodeCount);
    EXPECT_EQ(tooManyNodes.PartingsLeftOut, 1u);

    ASSERT_GT(parted.CellCount, whole.CellCount);
    const AcousticBakeResult tooManyCells = Bake(rooms, rooms.Bounds(), { .MaxCells = whole.CellCount }, nullptr, door);
    EXPECT_EQ(tooManyCells.SmallestCell, whole.SmallestCell);
    EXPECT_EQ(tooManyCells.PartingsLeftOut, 1u);
}

TEST(AcousticBake, ADoorHungOnTheFaceOfAWallIsAnOpeningOfTheWall)
{
    const std::array door{ DoorAcrossX({ kRoom + kWall + 0.1f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    const AcousticZone zone = BakeParted(TwoRooms(std::array{ kDoor }), door).Zone;
    ASSERT_EQ(zone.Openings.size(), 1u);
    EXPECT_NEAR(zone.Openings[0].Frame.Origin.X, kRoom + kWall * 0.5f, 0.02f);
    EXPECT_NEAR(zone.Openings[0].Depth, kWall, 0.01f);
    EXPECT_NEAR(zone.Openings[0].Area, 2.1f, 0.15f);
}

TEST(AcousticBake, TenKilometresFromTheOriginIsLikeAtIt)
{
    Level level = TwoRooms(std::array{ kDoor });
    const Vec3d away(10000.0f, 0.0f, -10000.0f);
    level.Move(away);
    const AcousticBakeResult result = Bake(level);
    ASSERT_EQ(result.Zone.Nodes.size(), 2u);
    ASSERT_EQ(result.Zone.Openings.size(), 1u);
    EXPECT_NEAR(result.Zone.Openings.front().Area, 2.1f, 0.3f);
    // Along the shared edge of two triangles, where a surface met twice would count twice.
    for (const float z : { 1.0f, 1.25f, 1.7f })
        EXPECT_EQ(SolidsBetween(result.Zone, away + Vec3d(-3.0f, 1.2f * z, z), away + Vec3d(9.0f, 1.2f * z, z)).size(), 2u) << z;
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
    Level level = FurnishedRooms();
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
    EXPECT_EQ(serial.GapsLeftOut, again.GapsLeftOut);
    EXPECT_EQ(serial.GapsLeftOut, parallel.GapsLeftOut);
}

TEST(AcousticBake, WorkersChangeNothingAboutAPartedPassage)
{
    const Level rooms = TwoRooms(std::array{ kDoor }, 4.0f);
    const std::array doors{ DoorAcrossX({ kRoom + 1.0f, 1.05f, 3.0f }, { 0.5f, 1.05f }),
                            DoorAcrossX({ kRoom + 2.6f, 1.05f, 3.0f }, { 0.5f, 1.05f }) };
    JobSystem jobs(4);
    const AcousticZone serial = BakeParted(rooms, doors).Zone;
    ASSERT_GE(serial.Openings.size(), 2u);
    ExpectSameZone(serial, Bake(rooms, rooms.Bounds(), {}, &jobs, doors).Zone);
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

    AcousticMaterials materials;
    std::vector<std::string> errors;
    materials.Declare("", { .Surfaces = { { .DecibelsPerSolid = 10.0f, .DecibelsPerMetre = 20.0f } } }, {}, errors);
    EXPECT_NEAR(SolidLossDecibels(one, materials), 14.0f, 0.01f);
    EXPECT_NEAR(SolidLossDecibels(two, materials), 28.0f, 0.01f);
    EXPECT_FLOAT_EQ(SolidLossDecibels(none, materials), 0.0f);
}

TEST(AcousticBake, NeighbourZonesWallsPartNodesAndAreNotCountedAsItsOwn)
{
    // The dividing wall belongs to the zone next door.
    Level level;
    AddShell(level, { kRoom * 2.0f + kWall, kHeight, kRoom });
    const auto own = static_cast<std::uint32_t>(level.Triangles.size());
    AddWallWithHoles(level, kRoom, kWall, {});
    const std::vector<std::uint8_t> materials(own, 1);
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    const AcousticBakeResult result = BakeAcousticZone(
        { .Geometry = geometry, .OwnTriangleCount = own, .Materials = materials, .Zone = level.Bounds() }, {});

    EXPECT_NE(FindAcousticNode(result.Zone, { 3.0f, 1.0f, 1.0f }), FindAcousticNode(result.Zone, { 9.0f, 1.0f, 1.0f }));
    EXPECT_TRUE(SolidsBetween(result.Zone, { 3.0f, 1.0f, 1.0f }, { 9.0f, 1.0f, 1.0f }).empty());
    const std::array surfaceTags = { GameplayTagId{}, GameplayTagId{ 9 } };
    const std::vector<SolidSpan> outer = SolidsBetween(result.Zone, { -3.0f, 1.0f, 1.0f }, { 3.0f, 1.0f, 1.0f }, surfaceTags);
    ASSERT_EQ(outer.size(), 1u);
    EXPECT_EQ(outer[0].Surface, surfaceTags[1]);
}

TEST(AcousticBakeDeath, RefusesWhatNoZoneCanBeBakedFrom)
{
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#endif
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const Level level = TwoRooms({});
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    const auto count = static_cast<std::uint32_t>(level.Triangles.size());
    const std::vector<std::uint8_t> tooFew(count - 1, 0);
    const AcousticBakeInput input{ .Geometry = geometry, .OwnTriangleCount = count, .Materials = {}, .Zone = level.Bounds() };
    const AcousticBakeInput moreThanAll{ .Geometry = geometry, .OwnTriangleCount = count + 1, .Materials = {}, .Zone = level.Bounds() };
    const AcousticBakeInput unnamed{ .Geometry = geometry, .OwnTriangleCount = count, .Materials = tooFew, .Zone = level.Bounds() };

    EXPECT_DEATH((void)BakeAcousticZone(input, { .SmallestCell = 0.0f }), "SmallestCell");
    EXPECT_DEATH((void)BakeAcousticZone(input, { .SmallestCell = 1e-9f }), "SmallestCell");
    EXPECT_DEATH((void)BakeAcousticZone(input, { .MaxCells = AcousticCell::kMaxValue + 1 }), "MaxCells");
    EXPECT_DEATH((void)BakeAcousticZone(moreThanAll, {}), "OwnTriangleCount");
    EXPECT_DEATH((void)BakeAcousticZone(unnamed, {}), "Materials");
}
