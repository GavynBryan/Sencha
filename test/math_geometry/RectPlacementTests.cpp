#include <math/geometry/2d/RectPlacement.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
constexpr float kStep = 16.0f;
const Rect2d kBounds(8.0f, 44.0f, 1264.0f, 668.0f);
const Rect2d kStation(8.0f, 560.0f, 260.0f, 152.0f);
} // namespace

TEST(RectPlacement, FindSpaceKeepsHomeWhenNothingIsThere)
{
    const Rect2d home(8.0f, 44.0f, 340.0f, 500.0f);
    EXPECT_EQ(FindSpace(home, std::vector<Rect2d>{ kStation }, kBounds, kStep), home);
}

TEST(RectPlacement, FindSpaceTakesTheFreePlaceNearestHome)
{
    const Rect2d card(972.0f, 300.0f, 300.0f, 360.0f);
    const Rect2d home(8.0f, 300.0f, 640.0f, 300.0f);
    const Rect2d placed = FindSpace(home, std::vector<Rect2d>{ kStation, card }, kBounds, kStep);
    EXPECT_EQ(placed.Size, home.Size) << "nothing is resized to make room";
    for (const Rect2d& taken : { kStation, card })
        EXPECT_FALSE(placed.Min().X < taken.Max().X && taken.Min().X < placed.Max().X && placed.Min().Y < taken.Max().Y
                     && taken.Min().Y < placed.Max().Y);
    EXPECT_LT((placed.Position - home.Position).Magnitude(), 300.0f) << "the nearest room, not any room";
}

TEST(RectPlacement, FindSpaceWithNoRoomStaysHomeOverWhatIsThere)
{
    const Rect2d everything = kBounds;
    const Rect2d home(8.0f, 300.0f, 640.0f, 300.0f);
    EXPECT_EQ(FindSpace(home, std::vector<Rect2d>{ everything }, kBounds, kStep), home);
}

TEST(RectPlacement, KeepInsideStopsAtTheBounds)
{
    const Rect2d card(970.0f, 340.0f, 300.0f, 330.0f);
    EXPECT_EQ(KeepInside(Vec2d(500.0f, 500.0f), card, kBounds), Vec2d(2.0f, 42.0f));
    const Rect2d taller(100.0f, 44.0f, 200.0f, 900.0f);
    EXPECT_EQ(KeepInside(Vec2d(0.0f, 200.0f), taller, kBounds), Vec2d(0.0f, 0.0f));
}

TEST(RectPlacement, FindSpaceWithNoGridToSearchStaysHome)
{
    const Rect2d home(8.0f, 300.0f, 640.0f, 300.0f);
    const std::vector<Rect2d> taken{ home };
    EXPECT_EQ(FindSpace(home, taken, kBounds, 0.0f), home);
    EXPECT_EQ(FindSpace(home, taken, kBounds, -16.0f), home);
}

TEST(RectPlacement, FindSpaceBringsAHomeOutsideTheBoundsInside)
{
    const Rect2d outside(2000.0f, 2000.0f, 640.0f, 300.0f);
    EXPECT_EQ(FindSpace(outside, {}, kBounds, kStep), MovedInside(outside, kBounds));
    EXPECT_EQ(MovedInside(outside, kBounds), Rect2d(632.0f, 412.0f, 640.0f, 300.0f));
}
