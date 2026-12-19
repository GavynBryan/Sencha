#include <debug/DebugWindowSet.h>

#include <gtest/gtest.h>

TEST(DebugWindowSet, AnOpenOverlayShowsEveryOpenWindow)
{
    DebugWindowSet windows;
    windows.FlagsOf("open") = { .Open = true };
    windows.FlagsOf("pinned") = { .Open = true, .Pinned = true };
    windows.FlagsOf("closed") = { .Open = false, .Pinned = true };

    EXPECT_TRUE(windows.Shows("open", DebugOverlayMode::Interactive));
    EXPECT_TRUE(windows.Shows("pinned", DebugOverlayMode::Interactive));
    EXPECT_FALSE(windows.Shows("closed", DebugOverlayMode::Interactive));
    EXPECT_FALSE(windows.Shows("never added", DebugOverlayMode::Interactive));
}

TEST(DebugWindowSet, AddingAWindowItHasKeepsItsFlags)
{
    DebugWindowSet windows;
    windows.FlagsOf("known") = { .Open = false, .Pinned = true };
    windows.AddWindow("known", true);
    windows.AddWindow("new", true);
    EXPECT_FALSE(windows.FlagsOf("known").Open);
    EXPECT_TRUE(windows.FlagsOf("known").Pinned);
    EXPECT_TRUE(windows.FlagsOf("new").Open);
}

TEST(DebugWindowSet, WhilePlayingOnlyAWindowBothOpenAndPinnedShows)
{
    DebugWindowSet windows;
    windows.FlagsOf("open") = { .Open = true };
    windows.FlagsOf("closed") = { .Open = false, .Pinned = true };
    EXPECT_FALSE(windows.ShowsAny(DebugOverlayMode::Passive));

    windows.FlagsOf("closed").Open = true;
    EXPECT_TRUE(windows.ShowsAny(DebugOverlayMode::Passive));
    EXPECT_TRUE(windows.Shows("closed", DebugOverlayMode::Passive)) << "a closed window forgot its pin";
    EXPECT_FALSE(windows.Shows("open", DebugOverlayMode::Passive));
    EXPECT_FALSE(windows.ShowsAny(DebugOverlayMode::Hidden));
}
