#include "../support/AcousticBaking.h"
#include "../support/AllocationCounter.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/SolidSpans.h>

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr GameplayTagId kStone{ 1 };
    constexpr GameplayTagId kWood{ 2 };

    std::vector<SolidSpan> Pair(std::vector<SolidCrossing> crossings)
    {
        SolidLine line;
        line.Crossings = std::move(crossings);
        PairSolidCrossings(line);
        return line.Spans;
    }
}

TEST(SolidSpans, OverlappingAndTouchingSolidsCountOnce)
{
    std::vector<SolidCrossing> overlapping = { { 1.0f, kStone, true }, { 2.0f, kWood, true }, { 3.0f, kStone, false }, { 4.0f, kWood, false } };
    const std::vector<SolidSpan> joined = Pair(overlapping);
    ASSERT_EQ(joined.size(), 1u);
    EXPECT_FLOAT_EQ(joined[0].Leave - joined[0].Enter, 3.0f);

    std::vector<SolidCrossing> touching = { { 1.0f, kStone, true }, { 2.0f, kStone, false }, { 2.0f, kStone, true }, { 3.0f, kStone, false } };
    EXPECT_EQ(Pair(touching).size(), 1u);
    std::vector<SolidCrossing> lined = { { 1.0f, kStone, true }, { 2.0f, kStone, false }, { 2.0f, kWood, true }, { 3.0f, kWood, false } };
    const std::vector<SolidSpan> two = Pair(lined);
    ASSERT_EQ(two.size(), 2u);

    GameplayTagRegistry tags;
    ASSERT_EQ(tags.RegisterTag("Stone"), kStone);
    ASSERT_EQ(tags.RegisterTag("Wood"), kWood);
    AcousticMaterials materials;
    std::vector<std::string> errors;
    materials.Declare("", { .Surfaces = { { .Surface = "Wood", .DecibelsPerSolid = 3.0f, .DecibelsPerMetre = 1.0f } } }, tags, errors);
    const AcousticMaterial ordinary;
    EXPECT_FLOAT_EQ(SolidLossDecibels(two, materials), ordinary.DecibelsPerSolid + ordinary.DecibelsPerMetre + 4.0f);
}

TEST(SolidSpans, SurfaceWithNoFarSideIsASolidOfNoThickness)
{
    std::vector<SolidCrossing> sheetThenWall = { { 1.0f, kStone, true }, { 5.0f, kWood, true }, { 6.0f, kWood, false } };
    const std::vector<SolidSpan> spans = Pair(sheetThenWall);
    ASSERT_EQ(spans.size(), 2u);
    EXPECT_FLOAT_EQ(spans[0].Leave - spans[0].Enter, 0.0f);
    EXPECT_FLOAT_EQ(spans[1].Leave - spans[1].Enter, 1.0f);
}

TEST(SolidSpans, WallsFlushToWithinRoundingAreTwo)
{
    for (const float apart : { -2e-4f, -1e-6f, 0.0f, 1e-6f, 2e-4f })
    {
        std::vector<SolidCrossing> crossings = { { 1.0f, kStone, true }, { 2.0f, kStone, false },
                                                 { 2.0f + apart, kWood, true }, { 3.0f, kWood, false } };
        const std::vector<SolidSpan> spans = Pair(crossings);
        ASSERT_EQ(spans.size(), 2u) << apart;
        EXPECT_EQ(spans[0].Surface, kStone);
        EXPECT_NEAR(spans[0].Leave, 2.0f, 1e-3f);
        EXPECT_EQ(spans[1].Surface, kWood);
        EXPECT_NEAR(spans[1].Enter, 2.0f, 1e-3f);
    }
}

TEST(SolidSpans, WallThinnerThanRoundingIsStillOneSolid)
{
    std::vector<SolidCrossing> crossings = { { 1.0f, kWood, true }, { 1.0005f, kWood, false } };
    EXPECT_EQ(Pair(crossings).size(), 1u);
}

TEST(SolidSpans, ALineAskedAgainAllocatesNothing)
{
    using namespace WalledRooms;
    const AcousticBakeResult result = Bake(TwoRooms(std::array{ kDoor }));
    SolidLine line;
    const auto ask = [&](float z)
    {
        line.Clear();
        AppendSolidCrossings(result.Zone, {}, { -3.0f, 1.0f, z }, { 15.0f, 1.0f, z }, line);
        PairSolidCrossings(line);
    };
    ask(1.0f);
    EXPECT_EQ(line.Spans.size(), 3u);
    const std::size_t before = AllocationCount();
    for (const float z : { 1.0f, 1.5f, 3.0f, 4.0f })
        ask(z);
    EXPECT_EQ(AllocationCount(), before);
}
