#include <gtest/gtest.h>

#include "CountingPanel.h"
#include "HeadlessDebugOverlay.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <debug/DebugWindowJson.h>

#include <memory>
#include <optional>
#include <string>

// What the overlay shows when a program is started again with the windows the last run
// saved. Each run has an ImGui context of its own; only the saved text passes between.

namespace
{
class DebugOverlayNextRunTest : public testing::Test
{
protected:
    void StartRun(int uiScale = 1, WindowExtent screen = { 1280, 720 })
    {
        Overlay = std::make_unique<HeadlessDebugOverlay>(nullptr, uiScale);
        Overlay->Screen = screen;
        if (SavedText.empty())
            return;
        const std::optional<JsonValue> saved = JsonParse(SavedText);
        ASSERT_TRUE(saved.has_value());
        EXPECT_TRUE(ReadDebugWindowsJson(*saved, Windows()));
    }

    void EndRun()
    {
        SavedText = WindowsAsText();
        Overlay.reset();
    }

    CountingPanel& AddPanel(const std::string& id)
    {
        auto panel = std::make_unique<CountingPanel>(id);
        CountingPanel& added = *panel;
        Overlay->View.AddPanel(std::move(panel));
        return added;
    }

    void DrawFrames(int count = 2)
    {
        for (int frame = 0; frame < count; ++frame)
            Overlay->DrawFrame();
    }

    void OpenOverlay()
    {
        Overlay->Debug.Open();
        DrawFrames();
    }

    // As a person does by dragging the window and its corner.
    void PutWindow(const std::string& id, const Rect2d& rect)
    {
        ImGui::SetWindowPos(("###" + id).c_str(), { rect.Position.X, rect.Position.Y });
        ImGui::SetWindowSize(("###" + id).c_str(), { rect.Size.X, rect.Size.Y });
        DrawFrames();
        ASSERT_EQ(RectOf(id), rect);
    }

    // A whole run in which the person opens one window and puts it somewhere.
    void RunThatPuts(const std::string& id, const Rect2d& rect, bool pinned, int uiScale = 1,
                     WindowExtent screen = { 1280, 720 })
    {
        StartRun(uiScale, screen);
        AddPanel(id);
        Windows().LayoutOf(id) = { .Open = true, .Pinned = pinned };
        OpenOverlay();
        PutWindow(id, rect);
        EndRun();
    }

    [[nodiscard]] DebugWindowSet& Windows() { return Overlay->View.Windows(); }
    [[nodiscard]] std::string WindowsAsText() { return JsonStringify(DebugWindowsToJson(Windows())); }

    std::unique_ptr<HeadlessDebugOverlay> Overlay;
    std::string SavedText;
};
}

TEST_F(DebugOverlayNextRunTest, AWindowKeptOnScreenIsThereInTheFirstFrame)
{
    const Rect2d put(500.0f, 300.0f, 250.0f, 180.0f);
    RunThatPuts("kept", put, true);

    StartRun();
    CountingPanel& kept = AddPanel("kept");
    EXPECT_EQ(Overlay->Input.Mode(), DebugOverlayMode::Passive);
    DrawFrames(1);
    EXPECT_EQ(kept.Draws, 1);
    EXPECT_EQ(RectOf("kept"), put);

    OpenOverlay();
    EXPECT_EQ(RectOf("kept"), put);
    EXPECT_EQ(WindowsAsText(), SavedText) << "only looking at the windows changed what is saved";
}

TEST_F(DebugOverlayNextRunTest, AnOpenWindowThatIsNotKeptShowsOnceTheOverlayOpens)
{
    const Rect2d put(500.0f, 300.0f, 250.0f, 180.0f);
    RunThatPuts("open", put, false);

    StartRun();
    CountingPanel& open = AddPanel("open");
    EXPECT_EQ(Overlay->Input.Mode(), DebugOverlayMode::Hidden);
    DrawFrames();
    EXPECT_EQ(open.Draws, 0);
    OpenOverlay();
    EXPECT_GT(open.Draws, 0);
    EXPECT_EQ(RectOf("open"), put);
}

TEST_F(DebugOverlayNextRunTest, APanelAddedLateGetsItsWindowBack)
{
    const Rect2d put(500.0f, 300.0f, 250.0f, 180.0f);
    RunThatPuts("late", put, true);

    StartRun();
    AddPanel("other");
    DrawFrames(3);
    CountingPanel& late = AddPanel("late");
    DrawFrames(1);
    EXPECT_EQ(late.Draws, 1);
    EXPECT_EQ(RectOf("late"), put);
}

TEST_F(DebugOverlayNextRunTest, AWindowWithNoPanelInThisRunIsStillSaved)
{
    RunThatPuts("absent", Rect2d(500.0f, 300.0f, 250.0f, 180.0f), true);
    const std::string first = SavedText;

    StartRun();
    AddPanel("other");
    EXPECT_EQ(Overlay->Input.Mode(), DebugOverlayMode::Hidden) << "drawing for a window that is not there";
    OpenOverlay();
    EndRun();
    EXPECT_EQ(SavedText, first);
}

TEST_F(DebugOverlayNextRunTest, AWindowHasTheSameProportionsAtAnotherScale)
{
    const WindowExtent large{ 2560, 1440 };
    RunThatPuts("a", Rect2d(1000.0f, 600.0f, 500.0f, 360.0f), true, 2, large);

    StartRun(1);
    AddPanel("a");
    DrawFrames();
    EXPECT_EQ(RectOf("a"), Rect2d(500.0f, 300.0f, 250.0f, 180.0f));
    EndRun();

    StartRun(2, large);
    AddPanel("a");
    DrawFrames();
    EXPECT_EQ(RectOf("a"), Rect2d(1000.0f, 600.0f, 500.0f, 360.0f));
}

TEST_F(DebugOverlayNextRunTest, AWindowDoesNotCreepFromRunToRun)
{
    const WindowExtent huge{ 3840, 2160 };
    const Rect2d put(1000.0f, 701.0f, 500.0f, 361.0f);
    RunThatPuts("a", put, true, 3, huge);
    for (int run = 0; run < 3; ++run)
    {
        StartRun(3, huge);
        AddPanel("a");
        DrawFrames();
        EXPECT_EQ(RectOf("a"), put);
        EndRun();
    }
}

TEST_F(DebugOverlayNextRunTest, ASmallerDisplayKeepsTheWindowOnItAndTheSavedPlaceToo)
{
    const Rect2d put(700.0f, 400.0f, 500.0f, 300.0f);
    RunThatPuts("a", put, true);
    const std::string first = SavedText;

    const WindowExtent small{ 480, 270 };
    StartRun(1, small);
    AddPanel("a");
    OpenOverlay();
    EXPECT_TRUE(IsOnScreen(RectOf("a"), small)) << RectOf("a");
    EndRun();
    EXPECT_EQ(SavedText, first);

    StartRun();
    AddPanel("a");
    DrawFrames();
    EXPECT_EQ(RectOf("a"), put);
}

TEST_F(DebugOverlayNextRunTest, ADefaultSizeTooLargeForTheDisplayIsNotSavedSmaller)
{
    StartRun(1, { 480, 270 });
    AddPanel("a").Size = Vec2d(600.0f, 400.0f);
    Windows().LayoutOf("a") = { .Open = true, .Pinned = true };
    DrawFrames();
    ASSERT_TRUE(IsOnScreen(RectOf("a"), Overlay->Screen));
    EndRun();

    StartRun();
    AddPanel("a");
    DrawFrames();
    EXPECT_EQ(RectOf("a").Size, Vec2d(600.0f, 400.0f));
}

TEST_F(DebugOverlayNextRunTest, AWindowMadeSmallerAndMovedAsideIsNotSavedSmaller)
{
    StartRun(1, { 480, 270 });
    AddPanel("a").Size = Vec2d(200.0f, 80.0f);
    AddPanel("b").Size = Vec2d(600.0f, 80.0f);
    Windows().LayoutOf("a") = { .Open = true, .Pinned = true };
    Windows().LayoutOf("b") = { .Open = true, .Pinned = true };
    DrawFrames();
    const Rect2d squeezed = RectOf("b");
    ASSERT_LT(squeezed.Width(), 600.0f);
    ASSERT_GT(squeezed.Position.Y, RectOf("a").Position.Y) << "not moved aside";
    EndRun();

    StartRun(1, { 480, 270 });
    AddPanel("b");
    DrawFrames();
    EXPECT_EQ(RectOf("b"), squeezed) << "the same display does not bring back the same place";
    EndRun();

    StartRun();
    AddPanel("b");
    DrawFrames();
    EXPECT_EQ(RectOf("b").Size, Vec2d(600.0f, 80.0f));
}

TEST_F(DebugOverlayNextRunTest, ACollapsedWindowComesBackOpenedOut)
{
    const Rect2d put(500.0f, 300.0f, 250.0f, 180.0f);
    StartRun();
    AddPanel("a");
    Windows().LayoutOf("a") = { .Open = true, .Pinned = true };
    OpenOverlay();
    PutWindow("a", put);
    ImGui::SetWindowCollapsed("###a", true);
    DrawFrames();
    EndRun();

    StartRun();
    CountingPanel& panel = AddPanel("a");
    DrawFrames();
    EXPECT_EQ(panel.Draws, 2);
    EXPECT_EQ(RectOf("a"), put);
}
