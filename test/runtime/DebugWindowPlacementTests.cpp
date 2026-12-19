#include <debug/DebugWindowPlacement.h>
#include <math/geometry/2d/RectPlacement.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
const Rect2d kScreen(8.0f, 27.0f, 1264.0f, 685.0f);
const Vec2d kLargeWindow(900.0f, 500.0f);
constexpr float kCascadeStep = 24.0f;
} // namespace

TEST(DebugWindowPlacement, WithNoRoomEachWindowLeavesTheOthersCornersShowing)
{
    std::vector<Rect2d> placed;
    for (int window = 0; window < 12; ++window)
    {
        const Rect2d place = FindDebugWindowRect(Rect2d(kScreen.Position, kLargeWindow), placed, kScreen, kCascadeStep);
        EXPECT_TRUE(std::ranges::none_of(placed, [&](const Rect2d& other) { return other.Position == place.Position; }))
            << "window " << window << " hides another's title bar at " << place;
        EXPECT_EQ(MovedInside(place, kScreen), place) << "window " << window << " is partly off the screen";
        placed.push_back(place);
    }
}

TEST(DebugWindowPlacement, AWindowDoesNotOpenAFewPointsFromAnothersTitleBar)
{
    const std::vector<Rect2d> taken{ Rect2d(kScreen.Position + Vec2d(3.0f, 2.0f), kLargeWindow) };
    const Rect2d place = FindDebugWindowRect(Rect2d(kScreen.Position, kLargeWindow), taken, kScreen, kCascadeStep);
    const Vec2d apart = place.Position - taken[0].Position;
    EXPECT_GE(std::max(apart.X, apart.Y), kCascadeStep) << place;
}

TEST(DebugWindowPlacement, AWindowAsLargeAsTheScreenStaysOnIt)
{
    const std::vector<Rect2d> taken{ kScreen };
    EXPECT_EQ(FindDebugWindowRect(kScreen, taken, kScreen, kCascadeStep), kScreen);
}

TEST(DebugWindowPlacement, AScreenThatShrankMovesAWindowAndThenMakesItSmaller)
{
    const Rect2d window(700.0f, 400.0f, 500.0f, 300.0f);
    EXPECT_EQ(FitInside(window, kScreen), window);
    EXPECT_EQ(FitInside(window, Rect2d(8.0f, 27.0f, 624.0f, 445.0f)), Rect2d(132.0f, 172.0f, 500.0f, 300.0f));
    EXPECT_EQ(FitInside(window, Rect2d(8.0f, 27.0f, 300.0f, 200.0f)), Rect2d(8.0f, 27.0f, 300.0f, 200.0f));
}
