#include "EditorTheme.h"
#include "overlay/AcousticLines.h"

#include <spatial/acoustic/AcousticZone.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
// Two rooms either side of a doorway 1 m wide and 2 m high, at x = 4, of which `open` m² is open.
AcousticZone TwoRoomsAndADoorway(float open)
{
    AcousticZone zone;
    zone.Nodes = { { .Centre = { 2.0f, 1.0f, 0.0f }, .Bounds = {} }, { .Centre = { 6.0f, 1.0f, 0.0f }, .Bounds = {} } };
    zone.Openings.push_back({ .NodeA = 0,
                              .NodeB = 1,
                              .Frame = { .Origin = { 4.0f, 1.0f, 0.0f },
                                         .Normal = { 1.0f, 0.0f, 0.0f },
                                         .Right = { 0.0f, 0.0f, 1.0f },
                                         .Up = { 0.0f, 1.0f, 0.0f },
                                         .HalfExtents = { 0.5f, 1.0f } },
                              .Area = open,
                              .Depth = 0.2f });
    return zone;
}

bool Drawn(const std::vector<EditorLineSegment>& lines, const Vec3d& a, const Vec3d& b)
{
    const auto at = [](const Vec3d& p, const Vec3d& q) { return (p - q).Magnitude() < 1.0e-4f; };
    return std::ranges::any_of(lines, [&](const EditorLineSegment& line) {
        return (at(line.A, a) && at(line.B, b)) || (at(line.A, b) && at(line.B, a));
    });
}
} // namespace

TEST(AcousticLines, DrawAnOpeningsRectangleItsNormalAndTheNodesItJoins)
{
    const std::vector<EditorLineSegment> lines = AcousticLines(TwoRoomsAndADoorway(2.0f));
    const Vec3d low[] = { { 4.0f, 0.0f, -0.5f }, { 4.0f, 0.0f, 0.5f } };
    const Vec3d high[] = { { 4.0f, 2.0f, -0.5f }, { 4.0f, 2.0f, 0.5f } };
    EXPECT_TRUE(Drawn(lines, low[0], low[1]));
    EXPECT_TRUE(Drawn(lines, high[0], high[1]));
    EXPECT_TRUE(Drawn(lines, low[0], high[0]));
    EXPECT_TRUE(Drawn(lines, low[1], high[1]));
    const Vec3d middle{ 4.0f, 1.0f, 0.0f };
    EXPECT_TRUE(Drawn(lines, middle, { 4.5f, 1.0f, 0.0f })) << "toward the second node";
    EXPECT_TRUE(Drawn(lines, middle, { 2.0f, 1.0f, 0.0f }));
    EXPECT_TRUE(Drawn(lines, middle, { 6.0f, 1.0f, 0.0f }));
}

TEST(AcousticLines, ColourAnOpeningByHowMuchOfItIsOpen)
{
    const auto has = [](float open, const Vec4& color) {
        const std::vector<EditorLineSegment> lines = AcousticLines(TwoRoomsAndADoorway(open));
        return std::ranges::count(lines, color, &EditorLineSegment::Color) == 5;
    };
    EXPECT_TRUE(has(2.0f, EditorTheme::AcousticOpen));
    EXPECT_TRUE(has(0.0f, EditorTheme::AcousticNearlyShut));
    EXPECT_TRUE(has(1.0f, Vec4::Lerp(EditorTheme::AcousticNearlyShut, EditorTheme::AcousticOpen, 0.5f)));
}

TEST(AcousticLines, ALevelWithNoAirDrawsNothing)
{
    EXPECT_TRUE(AcousticLines({}).empty());
}
