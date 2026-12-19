#include <gtest/gtest.h>

#include "CapturedLog.h"
#include "CountingPanel.h"
#include "HeadlessDebugOverlay.h"
#include "HeadlessWindow.h"

#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTranscript.h>
#include <core/json/JsonParser.h>
#include <debug/ConsolePanel.h>
#include <debug/DebugWindowJson.h>
#include <debug/TimingPanel.h>
#include <input/InputFrame.h>
#include <input/PlatformEventRouter.h>
#include <math/geometry/2d/Rect2d.h>
#include <time/TimingHistory.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

// The overlay's toolbar and windows, pressed where a person would press them,
// through the real event router and a real ImGui context with no renderer.

namespace
{
constexpr std::uint32_t kWindow = 1;

class DebugOverlayViewTest : public testing::Test
{
protected:
    explicit DebugOverlayViewTest(SDL_Window* window = nullptr, int uiScale = 1)
        : Headless(window, uiScale)
    {
        Headless.Screen = { 1280, 720 };
        Router.AddConsumer("debug_overlay", [this](const SDL_Event& event) { return Headless.Input.HandleEvent(event); });
    }

    CountingPanel& AddPanel(const std::string& id)
    {
        auto panel = std::make_unique<CountingPanel>(id);
        CountingPanel& added = *panel;
        Headless.View.AddPanel(std::move(panel));
        Ids.push_back(id);
        return added;
    }

    // True if the game was left with the event.
    bool Send(const SDL_Event& event)
    {
        const bool claimed = Router.Route(event, InputSnapshot, nullptr);
        Headless.Input.EndEventPump();
        return !claimed;
    }

    void DrawFrames(int count = 2)
    {
        for (int frame = 0; frame < count; ++frame)
            Headless.DrawFrame();
    }

    void PressToggleKey()
    {
        Send(OverlayToggleKey(SDL_EVENT_KEY_DOWN, kWindow));
        Send(OverlayToggleKey(SDL_EVENT_KEY_UP, kWindow));
        DrawFrames();
    }

    void ClickAt(ImVec2 at, std::uint8_t button = SDL_BUTTON_LEFT)
    {
        Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, kWindow, button, at));
        DrawFrames();
        Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, kWindow, button, at));
        DrawFrames();
    }

    // Moves the pointer over `area` until ImGui says it is on the item with this id.
    ImVec2 FindItem(ImGuiID item, const ImRect& area)
    {
        const float step = ImGui::GetFontSize() * 0.5f;
        for (float y = area.Min.y + step; y < area.Max.y; y += step)
            for (float x = area.Min.x + step; x < area.Max.x; x += step)
            {
                Send(MouseMotionEvent(kWindow, { x, y }));
                DrawFrames(1);
                if (ImGui::GetCurrentContext()->HoveredId == item)
                    return { x, y };
            }
        ADD_FAILURE() << "the item is not on the screen";
        return {};
    }

    void ClickToggle(const std::string& id)
    {
        ImGuiWindow* const toolbar = ImGui::FindWindowByName("##debug_toolbar");
        ASSERT_NE(toolbar, nullptr);
        ClickAt(FindItem(toolbar->GetID(("###" + id).c_str()), toolbar->Rect()));
    }

    void ClickTitleButton(const std::string& id, const char* button)
    {
        ImGuiWindow* const window = ImGui::FindWindowByName(("###" + id).c_str());
        ASSERT_NE(window, nullptr);
        ClickAt(FindItem(window->GetID(button), window->TitleBarRect()));
    }

    void ClickCloseButton(const std::string& id) { ClickTitleButton(id, "#CLOSE"); }
    void ClickCollapseButton(const std::string& id) { ClickTitleButton(id, "#COLLAPSE"); }

    void RightClickAt(ImVec2 at) { ClickAt(at, SDL_BUTTON_RIGHT); }

    // The menu's one entry.
    void ChooseKeepOnScreen()
    {
        ASSERT_TRUE(MenuIsOpen());
        ClickAt(ImGui::GetCurrentContext()->OpenPopupStack.back().Window->Rect().GetCenter());
    }

    [[nodiscard]] bool MenuIsOpen() const { return Headless.ImGuiInput.IsPopupOpen(); }

    ImVec2 TitleBarOf(const std::string& id)
    {
        const ImGuiWindow* const window = ImGui::FindWindowByName(("###" + id).c_str());
        return window != nullptr ? window->TitleBarRect().GetCenter() : ImVec2{};
    }

    ImVec2 EmptySpaceIn(const std::string& id)
    {
        const Rect2d window = RectOf(id);
        return { window.Max().X - 30.0f, window.Max().Y - 30.0f };
    }

    DebugWindowLayout& Layout(const std::string& id) { return Headless.View.Windows().LayoutOf(id); }

    // Whether the next frame draws the panel's window.
    bool Shows(CountingPanel& panel)
    {
        const int before = panel.Draws;
        DrawFrames(1);
        return panel.Draws > before;
    }

    std::string TextDrawn()
    {
        std::string text;
        Headless.DrawFrame([&] {
            ImGui::LogToBuffer();
            Headless.View.Draw({ .Mode = Headless.Input.Mode(), .GamePaused = Headless.GamePaused });
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    }

    HeadlessDebugOverlay Headless;
    PlatformEventRouter Router;
    InputFrame InputSnapshot;
    std::vector<std::string> Ids;
};

class DebugOverlayAtScaleTwoTest : public DebugOverlayViewTest
{
protected:
    DebugOverlayAtScaleTwoTest()
        : DebugOverlayViewTest(nullptr, 2)
    {
    }
};

struct OwnsWindow
{
    HeadlessWindow Native;
};

// The real console, registered before another panel as the engine does.
class DebugOverlayConsoleTest : protected OwnsWindow, public DebugOverlayViewTest
{
protected:
    DebugOverlayConsoleTest()
        : DebugOverlayViewTest(Native.Handle())
    {
        Service.Registry().RegisterCommand({
            .Name = "ping",
            .Owner = "test",
            .Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
                ++Pings;
                return ConsoleResult{};
            },
        });
        Headless.View.AddPanel(std::make_unique<ConsolePanel>(Headless.History, Service,
                                                              Headless.Logging.GetLogger(kConsoleLogCategory)));
    }

    void TypePing()
    {
        Send(TextEvent(kWindow, "ping"));
        DrawFrames();
        Send(KeyEvent(SDL_EVENT_KEY_DOWN, kWindow, SDL_SCANCODE_RETURN, SDLK_RETURN));
        Send(KeyEvent(SDL_EVENT_KEY_UP, kWindow, SDL_SCANCODE_RETURN, SDLK_RETURN));
        DrawFrames();
    }

    ConsoleService Service;
    int Pings = 0;
};
} // namespace

TEST_F(DebugOverlayConsoleTest, OpeningShowsOnlyTheConsoleReadyToType)
{
    CountingPanel& other = AddPanel("other");
    PressToggleKey();
    EXPECT_FALSE(Shows(other));
    EXPECT_TRUE(SDL_TextInputActive(Native.Handle()));

    TypePing();
    EXPECT_EQ(Pings, 1) << "typing needed a click first";
}

TEST_F(DebugOverlayConsoleTest, TheConsoleIsReadyToTypeHoweverTheOverlayOpened)
{
    CountingPanel& other = AddPanel("other");
    Layout("other").Open = true;

    // What console.open does from a command line.
    Headless.Debug.Open();
    Send({});
    DrawFrames(3);
    ASSERT_TRUE(Shows(other));
    TypePing();
    EXPECT_EQ(Pings, 1) << "another window took the focus";

    ClickAt(EmptySpaceIn("other"));
    Headless.Debug.Close();
    Headless.Debug.Open();
    Send({});
    DrawFrames(3);
    TypePing();
    EXPECT_EQ(Pings, 2) << "closed and opened again between two frames";
    EXPECT_EQ(ImGui::GetCurrentContext()->NavWindow->RootWindow, ImGui::FindWindowByName("###console"));
}

TEST_F(DebugOverlayConsoleTest, TheConsoleIsReadyToTypeWithWindowsFromTheLastRun)
{
    CountingPanel& other = AddPanel("other");
    const std::optional<JsonValue> saved = JsonParse(R"({"windows": {
        "console": {"open": true, "pinned": true, "x": 20, "y": 60, "width": 600, "height": 300},
        "other": {"open": true, "pinned": true, "x": 400, "y": 200, "width": 300, "height": 300}}})");
    ASSERT_TRUE(saved.has_value() && ReadDebugWindowsJson(*saved, Headless.View.Windows()));
    DrawFrames();
    ASSERT_GT(other.Draws, 0);

    PressToggleKey();
    TypePing();
    EXPECT_EQ(Pings, 1) << "typing needed a click first";
}

TEST_F(DebugOverlayConsoleTest, ARightClickOnTheLogOpensTheWindowsMenu)
{
    PressToggleKey();
    const Rect2d console = RectOf("console");
    RightClickAt({ console.Center().X, console.Center().Y });
    EXPECT_TRUE(MenuIsOpen());
    EXPECT_FALSE(Layout("console").Pinned);
    ChooseKeepOnScreen();
    EXPECT_TRUE(Layout("console").Pinned);
}

TEST_F(DebugOverlayConsoleTest, AKeptConsoleHasNoActiveFieldWhilePlaying)
{
    Layout("console").Pinned = true;
    PressToggleKey();
    ASSERT_TRUE(ImGui::IsAnyItemActive());

    // The command closes the overlay, after which the console wants its field back.
    Service.Registry().RegisterCommand({
        .Name = "leave",
        .Owner = "test",
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
            Headless.Debug.Close();
            return ConsoleResult{};
        },
    });
    Send(TextEvent(kWindow, "leave"));
    DrawFrames();
    Send(KeyEvent(SDL_EVENT_KEY_DOWN, kWindow, SDL_SCANCODE_RETURN, SDLK_RETURN));
    DrawFrames(1);
    Send(KeyEvent(SDL_EVENT_KEY_UP, kWindow, SDL_SCANCODE_RETURN, SDLK_RETURN));
    DrawFrames(3);
    ASSERT_EQ(Headless.Input.Mode(), DebugOverlayMode::Passive);
    EXPECT_FALSE(ImGui::IsAnyItemActive());
    EXPECT_FALSE(SDL_TextInputActive(Native.Handle()));
}

TEST_F(DebugOverlayConsoleTest, AKeptConsoleLetsGoOfTheKeyboardAsSoonAsTheOverlayCloses)
{
    Layout("console").Pinned = true;
    PressToggleKey();
    ASSERT_TRUE(SDL_TextInputActive(Native.Handle()));

    // Closed by something other than an event, after the frame's events.
    Headless.Debug.Close();
    DrawFrames(1);
    EXPECT_FALSE(ImGui::IsAnyItemActive());
    EXPECT_FALSE(SDL_TextInputActive(Native.Handle()));
}

TEST_F(DebugOverlayConsoleTest, TheConsoleAndTheTimingWindowFitSideBySide)
{
    TimingHistory timings;
    Headless.View.AddPanel(std::make_unique<TimingPanel>(timings));
    PressToggleKey();
    Layout("timing").Open = true;
    DrawFrames();
    EXPECT_FALSE(RectOf("console").Overlaps(RectOf("timing")))
        << RectOf("console") << " and " << RectOf("timing");
    EXPECT_TRUE(IsOnScreen(RectOf("console"), Headless.Screen));
    EXPECT_TRUE(IsOnScreen(RectOf("timing"), Headless.Screen));
}

TEST_F(DebugOverlayAtScaleTwoTest, AWindowOpensTwiceItsSizeOnTheScreen)
{
    AddPanel("a").Size = Vec2d(300.0f, 200.0f);
    AddPanel("large").Size = Vec2d(620.0f, 400.0f);
    PressToggleKey();
    ClickToggle("a");
    ClickToggle("large");
    EXPECT_EQ(RectOf("a").Size, Vec2d(600.0f, 400.0f));
    EXPECT_TRUE(IsOnScreen(RectOf("large"), Headless.Screen)) << RectOf("large");
}

TEST_F(DebugOverlayAtScaleTwoTest, EveryToggleCanBeReachedWhenTheyDoNotFitInOneRow)
{
    for (const char* id : { "Navigation", "Navigation agents", "Perception", "Render Stats", "Movement", "Last" })
        AddPanel(id);
    PressToggleKey();
    ClickToggle("Last");
    EXPECT_TRUE(Layout("Last").Open);
    ClickCloseButton("Last");
    EXPECT_FALSE(Layout("Last").Open) << "the toolbar covers the window's title bar";
}

TEST_F(DebugOverlayAtScaleTwoTest, WindowsWithNoRoomLeaveEachOthersTitleBarsShowing)
{
    for (const char* id : { "a", "b", "c" })
        AddPanel(id).Size = Vec2d(500.0f, 250.0f);
    PressToggleKey();
    for (const std::string& id : Ids)
        ClickToggle(id);
    const float titleBar = ImGui::GetFrameHeight();
    EXPECT_GE((RectOf("b").Position - RectOf("a").Position).Y, titleBar);
    EXPECT_GE((RectOf("c").Position - RectOf("b").Position).Y, titleBar);
}

TEST_F(DebugOverlayViewTest, AWindowOpensAndClosesFromTheToolbarAndItsOwnButton)
{
    AddPanel("first");
    CountingPanel& second = AddPanel("second");
    PressToggleKey();
    ASSERT_FALSE(Shows(second));

    ClickToggle("second");
    EXPECT_TRUE(Shows(second));
    ClickToggle("second");
    EXPECT_FALSE(Shows(second));

    ClickToggle("second");
    ASSERT_TRUE(Shows(second));
    ClickCloseButton("second");
    EXPECT_FALSE(Shows(second));
    ClickToggle("second");
    EXPECT_TRUE(Shows(second));
}

TEST_F(DebugOverlayViewTest, AWindowOpenedFromTheToolbarComesToTheFront)
{
    AddPanel("first");
    AddPanel("second");
    PressToggleKey();
    ClickToggle("second");
    ClickToggle("first");
    EXPECT_EQ(ImGui::GetCurrentContext()->NavWindow, ImGui::FindWindowByName("###first"));
}

TEST_F(DebugOverlayViewTest, OnlyAWindowKeptOnScreenShowsWhilePlaying)
{
    CountingPanel& kept = AddPanel("kept");
    CountingPanel& other = AddPanel("other");
    Layout("kept").Open = true;
    Layout("other").Open = true;
    PressToggleKey();
    RightClickAt(EmptySpaceIn("kept"));
    ChooseKeepOnScreen();
    ASSERT_TRUE(Layout("kept").Pinned);

    PressToggleKey();
    EXPECT_EQ(Headless.Input.Mode(), DebugOverlayMode::Passive);
    EXPECT_TRUE(Shows(kept));
    EXPECT_FALSE(Shows(other));

    PressToggleKey();
    EXPECT_TRUE(Shows(kept));
    EXPECT_TRUE(Shows(other));
    ClickCloseButton("kept");
    PressToggleKey();
    EXPECT_EQ(Headless.Input.Mode(), DebugOverlayMode::Hidden);
}

TEST_F(DebugOverlayViewTest, ARightClickOnlyOpensAMenuAndItsEntryTogglesKeeping)
{
    AddPanel("a");
    PressToggleKey();
    ClickToggle("a");
    const Rect2d placed = RectOf("a");

    for (const ImVec2 at : { EmptySpaceIn("a"), TitleBarOf("a") })
    {
        RightClickAt(at);
        ASSERT_TRUE(MenuIsOpen());
        EXPECT_FALSE(Layout("a").Pinned) << "the right click alone kept the window";
        ChooseKeepOnScreen();
        EXPECT_TRUE(Layout("a").Pinned);
        EXPECT_FALSE(MenuIsOpen());

        RightClickAt(at);
        EXPECT_TRUE(Layout("a").Pinned);
        ChooseKeepOnScreen();
        EXPECT_FALSE(Layout("a").Pinned) << "choosing it again does not undo it";
    }
    EXPECT_EQ(RectOf("a"), placed);
}

TEST_F(DebugOverlayViewTest, DismissingTheMenuChangesNothing)
{
    AddPanel("a");
    PressToggleKey();
    ClickToggle("a");

    RightClickAt(TitleBarOf("a"));
    ASSERT_TRUE(MenuIsOpen());
    ClickAt({ 900.0f, 600.0f });
    EXPECT_FALSE(MenuIsOpen());
    EXPECT_FALSE(Layout("a").Pinned);

    RightClickAt(TitleBarOf("a"));
    ASSERT_TRUE(MenuIsOpen());
    EXPECT_TRUE(Headless.Input.HandleBack(true));
    DrawFrames();
    EXPECT_FALSE(MenuIsOpen());
    EXPECT_TRUE(Headless.Debug.IsOpen());
    EXPECT_FALSE(Layout("a").Pinned);
}

TEST_F(DebugOverlayViewTest, AWindowKeptOnScreenStaysWhereThePersonPutIt)
{
    AddPanel("a");
    PressToggleKey();
    ClickToggle("a");
    const ImVec2 grabbed = TitleBarOf("a");
    Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, kWindow, SDL_BUTTON_LEFT, grabbed));
    DrawFrames();
    Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, kWindow, SDL_BUTTON_LEFT, { grabbed.x + 437.0f, grabbed.y + 211.0f }));
    DrawFrames();
    const Rect2d put = RectOf("a");

    RightClickAt(TitleBarOf("a"));
    ChooseKeepOnScreen();
    ASSERT_TRUE(Layout("a").Pinned);
    EXPECT_EQ(RectOf("a"), put);
    PressToggleKey();
    EXPECT_EQ(RectOf("a"), put);
    PressToggleKey();
    EXPECT_EQ(RectOf("a"), put);
}

TEST_F(DebugOverlayViewTest, TheToolbarSaysWhetherTheGameIsPausedAndWhatIsKeptOnScreen)
{
    AddPanel("kept");
    Layout("kept").Pinned = true;
    PressToggleKey();
    EXPECT_NE(TextDrawn().find("kept *"), std::string::npos) << TextDrawn();
    EXPECT_NE(TextDrawn().find("LIVE"), std::string::npos) << TextDrawn();

    Headless.GamePaused = true;
    EXPECT_NE(TextDrawn().find("PAUSED"), std::string::npos) << TextDrawn();
    EXPECT_EQ(TextDrawn().find("LIVE"), std::string::npos) << TextDrawn();
}

TEST_F(DebugOverlayViewTest, AClosedOverlayGivesImGuiNoWork)
{
    AddPanel("other");
    Layout("other").Open = true;
    PressToggleKey();
    PressToggleKey();
    const int frames = ImGui::GetFrameCount();
    DrawFrames(3);
    EXPECT_EQ(ImGui::GetFrameCount(), frames);
}

TEST_F(DebugOverlayViewTest, TheGameGetsAClickAndAKeyOverAWindowKeptOnScreen)
{
    CountingPanel& kept = AddPanel("kept");
    Layout("kept") = { .Open = true, .Pinned = true };
    DrawFrames();
    const ImVec2 button = kept.ButtonCentre;

    EXPECT_TRUE(Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, kWindow, SDL_BUTTON_LEFT, button)));
    DrawFrames();
    EXPECT_TRUE(Send(MouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, kWindow, SDL_BUTTON_LEFT, button)));
    EXPECT_TRUE(Send(KeyEvent(SDL_EVENT_KEY_DOWN, kWindow, SDL_SCANCODE_W, SDLK_W)));
    DrawFrames();
    EXPECT_EQ(kept.Presses, 0);
    EXPECT_FALSE(Headless.Input.HandleBack(true));
    EXPECT_FALSE(InputSnapshot.UiCapture.Mouse);

    PressToggleKey();
    ClickAt(button);
    EXPECT_EQ(kept.Presses, 1) << "the window does not take input again once the overlay opens";
}

TEST_F(DebugOverlayViewTest, AKeptWindowStaysPutAsTheOverlayOpensAndCloses)
{
    AddPanel("kept");
    Layout("kept") = { .Open = true, .Pinned = true };
    DrawFrames();
    const Rect2d playing = RectOf("kept");
    PressToggleKey();
    EXPECT_EQ(RectOf("kept"), playing);
    PressToggleKey();
    EXPECT_EQ(RectOf("kept"), playing);
}

TEST_F(DebugOverlayViewTest, WindowsOpenBesideEachOtherWhileThereIsRoom)
{
    Headless.Screen = { 1920, 1080 };
    for (const char* id : { "a", "b", "c", "d" })
        AddPanel(id).Size = Vec2d(620.0f, 480.0f);
    PressToggleKey();
    for (const std::string& id : Ids)
        ClickToggle(id);
    for (const std::string& a : Ids)
        for (const std::string& b : Ids)
            EXPECT_TRUE(a == b || !RectOf(a).Overlaps(RectOf(b))) << a << " and " << b;
}

TEST_F(DebugOverlayViewTest, WindowsWithNoRoomOpenAStepApart)
{
    for (const char* id : { "a", "b", "c" })
        AddPanel(id).Size = Vec2d(900.0f, 500.0f);
    PressToggleKey();
    for (const std::string& id : Ids)
        ClickToggle(id);
    EXPECT_NE(RectOf("a").Position, RectOf("b").Position);
    EXPECT_NE(RectOf("b").Position, RectOf("c").Position);
    EXPECT_NE(RectOf("a").Position, RectOf("c").Position);
}

TEST_F(DebugOverlayViewTest, AWindowReopensWhereItWasUnlessSomethingIsThere)
{
    AddPanel("a");
    AddPanel("b");
    PressToggleKey();
    ClickToggle("a");
    const Rect2d first = RectOf("a");
    ClickToggle("a");
    ClickToggle("a");
    EXPECT_EQ(RectOf("a"), first);

    ClickToggle("a");
    ClickToggle("b");
    ASSERT_EQ(RectOf("b"), first);
    ClickToggle("a");
    EXPECT_FALSE(RectOf("a").Overlaps(RectOf("b")));
    EXPECT_EQ(Layout("a").Rect, RectOf("a")) << "the next run would put it back on top of the other";
}

TEST_F(DebugOverlayViewTest, AChangedTitleKeepsTheWindow)
{
    CountingPanel& panel = AddPanel("a");
    AddPanel("b");
    Layout("b").Open = true;
    Layout("a").Open = true;
    PressToggleKey();
    const Rect2d before = RectOf("a");
    const std::size_t windows = static_cast<std::size_t>(ImGui::GetCurrentContext()->Windows.Size);

    panel.Title = "Something else";
    EXPECT_TRUE(Shows(panel));
    EXPECT_EQ(RectOf("a"), before);
    EXPECT_EQ(static_cast<std::size_t>(ImGui::GetCurrentContext()->Windows.Size), windows);
}

TEST_F(DebugOverlayViewTest, AShrinkingScreenKeepsWindowsOnIt)
{
    AddPanel("a").Size = Vec2d(620.0f, 400.0f);
    AddPanel("b").Size = Vec2d(620.0f, 400.0f);
    PressToggleKey();
    ClickToggle("a");
    ClickToggle("b");

    Headless.Screen = { 640, 480 };
    DrawFrames();
    EXPECT_TRUE(IsOnScreen(RectOf("a"), Headless.Screen)) << RectOf("a");
    EXPECT_TRUE(IsOnScreen(RectOf("b"), Headless.Screen)) << RectOf("b");
}

TEST_F(DebugOverlayViewTest, AWindowGoesBackWhereItWasWhenTheScreenGrowsAgain)
{
    AddPanel("a").Size = Vec2d(620.0f, 400.0f);
    AddPanel("b").Size = Vec2d(620.0f, 400.0f);
    PressToggleKey();
    ClickToggle("a");
    ClickToggle("b");
    const Rect2d before = RectOf("b");

    Headless.Screen = { 400, 300 };
    DrawFrames();
    ASSERT_NE(RectOf("b"), before);
    Headless.Screen = { 1280, 720 };
    DrawFrames();
    EXPECT_EQ(RectOf("b"), before);
}

TEST_F(DebugOverlayViewTest, AWindowReopenedSmallerAndAsideGrowsBackWithTheScreen)
{
    Headless.Screen = { 480, 270 };
    AddPanel("wide").Size = Vec2d(600.0f, 80.0f);
    AddPanel("other").Size = Vec2d(200.0f, 80.0f);
    PressToggleKey();
    ClickToggle("wide");
    const Rect2d alone = RectOf("wide");
    ClickToggle("wide");
    ClickToggle("other");
    ClickToggle("wide");
    ASSERT_NE(RectOf("wide").Position, alone.Position);
    ASSERT_LT(RectOf("wide").Width(), 600.0f);

    Headless.Screen = { 1280, 720 };
    DrawFrames();
    EXPECT_EQ(RectOf("wide").Size, Vec2d(600.0f, 80.0f));
}

TEST_F(DebugOverlayViewTest, ASecondPanelWithTheSameIdIsLeftOut)
{
    CapturedLog& log = Headless.Logging.AddSink<CapturedLog>();
    CountingPanel& first = AddPanel("same");
    Layout("same").Open = true;
    Headless.View.AddPanel(std::make_unique<CountingPanel>("same"));
    EXPECT_EQ(log.Count(LogLevel::Error, "same"), 1u);

    PressToggleKey();
    EXPECT_TRUE(Shows(first));
    EXPECT_TRUE(Layout("same").Open) << "the refused panel reset the first one's window";
}

TEST_F(DebugOverlayViewTest, ACollapsedWindowKeepsItsSize)
{
    CountingPanel& panel = AddPanel("a");
    PressToggleKey();
    ClickToggle("a");
    const Rect2d open = RectOf("a");
    ClickCollapseButton("a");
    ASSERT_FALSE(Shows(panel));

    ClickToggle("a");
    ClickToggle("a");
    ClickCollapseButton("a");
    EXPECT_TRUE(Shows(panel));
    EXPECT_EQ(RectOf("a"), open);
}

TEST_F(DebugOverlayViewTest, EachOpeningIsToldToThePanelsOnce)
{
    CountingPanel& panel = AddPanel("a");
    PressToggleKey();
    DrawFrames(3);
    EXPECT_EQ(panel.Openings, 1);
    PressToggleKey();
    PressToggleKey();
    EXPECT_EQ(panel.Openings, 2);
}
