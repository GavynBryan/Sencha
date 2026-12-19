#include <debug/DebugWindowSet.h>

#include <gtest/gtest.h>

#include <initializer_list>

namespace
{
DebugWindowSet WithWindows(std::initializer_list<const char*> ids)
{
    DebugWindowSet windows;
    for (const char* const id : ids)
        windows.AddWindow(id, false);
    return windows;
}
}

TEST(DebugWindowSet, AnOpenOverlayShowsEveryOpenWindow)
{
    DebugWindowSet windows = WithWindows({ "open", "pinned", "closed" });
    windows.LayoutOf("open") = { .Open = true };
    windows.LayoutOf("pinned") = { .Open = true, .Pinned = true };
    windows.LayoutOf("closed") = { .Open = false, .Pinned = true };

    EXPECT_TRUE(windows.Shows("open", DebugOverlayMode::Interactive));
    EXPECT_TRUE(windows.Shows("pinned", DebugOverlayMode::Interactive));
    EXPECT_FALSE(windows.Shows("closed", DebugOverlayMode::Interactive));
    EXPECT_FALSE(windows.Shows("never added", DebugOverlayMode::Interactive));
}

TEST(DebugWindowSet, AddingAWindowItHasKeepsItsLayout)
{
    DebugWindowSet windows;
    windows.LayoutOf("known") = { .Open = false, .Pinned = true };
    windows.AddWindow("known", true);
    windows.AddWindow("new", true);
    EXPECT_FALSE(windows.LayoutOf("known").Open);
    EXPECT_TRUE(windows.LayoutOf("known").Pinned);
    EXPECT_TRUE(windows.LayoutOf("new").Open);
}

TEST(DebugWindowSet, WhilePlayingOnlyAWindowBothOpenAndPinnedShows)
{
    DebugWindowSet windows = WithWindows({ "open", "closed" });
    windows.LayoutOf("open") = { .Open = true };
    windows.LayoutOf("closed") = { .Open = false, .Pinned = true };
    EXPECT_FALSE(windows.ShowsAny(DebugOverlayMode::Passive));

    windows.LayoutOf("closed").Open = true;
    EXPECT_TRUE(windows.ShowsAny(DebugOverlayMode::Passive));
    EXPECT_TRUE(windows.Shows("closed", DebugOverlayMode::Passive)) << "a closed window forgot its pin";
    EXPECT_FALSE(windows.Shows("open", DebugOverlayMode::Passive));
    EXPECT_FALSE(windows.ShowsAny(DebugOverlayMode::Hidden));
}

TEST(DebugWindowSet, ALayoutForAWindowNotAddedYetShowsNothingUntilItIs)
{
    DebugWindowSet windows;
    windows.LayoutOf("later") = { .Open = true, .Pinned = true };
    EXPECT_FALSE(windows.ShowsAny(DebugOverlayMode::Passive));
    EXPECT_FALSE(windows.Shows("later", DebugOverlayMode::Interactive));

    windows.AddWindow("later", false);
    EXPECT_TRUE(windows.ShowsAny(DebugOverlayMode::Passive));
    EXPECT_TRUE(windows.Shows("later", DebugOverlayMode::Interactive));
}
