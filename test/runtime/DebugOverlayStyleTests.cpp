#include <debug/DebugOverlayColors.h>
#include <debug/DebugUiScale.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>

namespace
{
bool SameColor(const ImVec4& a, const ImVec4& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}
} // namespace

TEST(DebugUiScale, FollowsTheDisplayToTheNearestWholeNumber)
{
    EXPECT_EQ(ChooseDebugUiScale(0, 1.0f), 1);
    EXPECT_EQ(ChooseDebugUiScale(0, 1.25f), 1);
    EXPECT_EQ(ChooseDebugUiScale(0, 1.75f), 2);
    EXPECT_EQ(ChooseDebugUiScale(0, 2.0f), 2);
}

TEST(DebugUiScale, AnAskedForScaleWinsOverTheDisplay)
{
    EXPECT_EQ(ChooseDebugUiScale(1, 2.0f), 1);
    EXPECT_EQ(ChooseDebugUiScale(3, 1.0f), 3);
}

TEST(DebugUiScale, StaysReadableAndWithinItsBounds)
{
    EXPECT_EQ(ChooseDebugUiScale(0, 0.0f), 1);
    EXPECT_EQ(ChooseDebugUiScale(0, 0.4f), 1);
    EXPECT_EQ(ChooseDebugUiScale(-3, 1.0f), 1);
    EXPECT_EQ(ChooseDebugUiScale(0, 100.0f), kLargestDebugUiScale);
    EXPECT_EQ(ChooseDebugUiScale(std::numeric_limits<int>::max(), 1.0f), kLargestDebugUiScale);
}

TEST(DebugOverlayColors, EveryLogLevelHasItsOwnColor)
{
    const auto& levels = EnumSchema<LogLevel>::Values;
    for (const auto& a : levels)
        for (const auto& b : levels)
            EXPECT_EQ(a.Value == b.Value, SameColor(DebugColors::OfLogLevel(a.Value), DebugColors::OfLogLevel(b.Value)))
                << a.Name << " and " << b.Name;
}
