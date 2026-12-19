#include <gtest/gtest.h>

#include "CapturedLog.h"
#include "HeadlessDebugOverlay.h"
#include "HeadlessWindow.h"

#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTranscript.h>
#include <debug/ConsolePanel.h>
#include <debug/TimingPanel.h>
#include <input/InputFrame.h>
#include <input/PlatformEventRouter.h>
#include <math/geometry/2d/Rect2d.h>
#include <time/TimingHistory.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <memory>
#include <string>
#include <vector>

// The overlay's toolbar and windows, pressed where a person would press them,
// through the real event router and a real ImGui context with no renderer.

namespace
{
constexpr std::uint32_t kWindow = 1;

struct CountingPanel : IDebugPanel
{
    explicit CountingPanel(std::string id)
        : Id(id)
        , Title(std::move(id))
    {
    }

    DebugWindowDesc Describe() const override
    {
        return { .Id = Id, .Title = Title, .DefaultSize = Size, .OpenByDefault = OpenByDefault };
    }
    void DrawContents() override
    {
        ++Draws;
        if (ImGui::Button("Press", { 100.0f, 30.0f }))
            ++Presses;
        ButtonCentre = ImGui::GetItemRectMin();
        ButtonCentre.x += 50.0f;
        ButtonCentre.y += 15.0f;
    }
    void OnOverlayOpened() override { ++Openings; }

    std::string Id;
    std::string Title;
    Vec2d Size{ 200.0f, 150.0f };
    bool OpenByDefault = false;
    int Draws = 0;
    int Presses = 0;
    int Openings = 0;
    ImVec2 ButtonCentre{};
};

Rect2d RectOf(const std::string& id)
{
    const ImGuiWindow* const window = ImGui::FindWindowByName(("###" + id).c_str());
    if (window == nullptr)
    {
        ADD_FAILURE() << "no window has the id " << id;
        return {};
    }
    return Rect2d(window->Pos.x, window->Pos.y, window->SizeFull.x, window->SizeFull.y);
}

bool IsOnScreen(const Rect2d& window, WindowExtent screen)
{
    return window.Min().X >= 0.0f && window.Min().Y >= 0.0f && window.Max().X <= static_cast<float>(screen.Width)
        && window.Max().Y <= static_cast<float>(screen.Height);
}

class DebugOverlayViewTest : public testing::Test
{
protected:
    explicit DebugOverlayViewTest(SDL_Window* window = nullptr)
        : Headless(window)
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

    // Toggles stand in the toolbar in the order their panels were added.
    void ClickToggle(const std::string& id)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        float left = style.WindowPadding.x + style.ItemSpacing.x * 0.5f;
        for (const std::string& other : Ids)
        {
            const bool pinned = Flags(other).Pinned;
            const float width = ImGui::CalcTextSize((pinned ? other + " *" : other).c_str()).x;
            if (other == id)
            {
                ClickAt({ left + width * 0.5f, ImGui::GetFrameHeight() * 0.5f });
                return;
            }
            left += width + style.ItemSpacing.x * 2.0f;
        }
        FAIL() << id << " has no toggle";
    }

    void ClickCloseButton(const std::string& id)
    {
        const Rect2d window = RectOf(id);
        ClickAt({ window.Max().X - 12.0f, window.Min().Y + 9.0f });
    }

    void RightClickAt(ImVec2 at)
    {
        ClickAt(at, SDL_BUTTON_RIGHT);
        MenuOpenedAt = at;
    }

    // The menu opens with its one entry just inside the pointer.
    void ChooseKeepOnScreen() { ClickAt({ MenuOpenedAt.x + 20.0f, MenuOpenedAt.y + 14.0f }); }

    [[nodiscard]] bool MenuIsOpen() const { return Headless.ImGuiInput.IsPopupOpen(); }

    ImVec2 TitleBarOf(const std::string& id)
    {
        const Rect2d window = RectOf(id);
        return { window.Center().X, window.Min().Y + 9.0f };
    }

    ImVec2 EmptySpaceIn(const std::string& id)
    {
        const Rect2d window = RectOf(id);
        return { window.Max().X - 30.0f, window.Max().Y - 30.0f };
    }

    DebugWindowFlags& Flags(const std::string& id) { return Headless.View.Windows().FlagsOf(id); }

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
    ImVec2 MenuOpenedAt{};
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
        Ids.push_back("Console");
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
    Flags("other").Open = true;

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

TEST_F(DebugOverlayConsoleTest, ARightClickOnTheLogOpensTheWindowsMenu)
{
    PressToggleKey();
    const Rect2d console = RectOf("console");
    RightClickAt({ console.Center().X, console.Center().Y });
    EXPECT_TRUE(MenuIsOpen());
    EXPECT_FALSE(Flags("console").Pinned);
    ChooseKeepOnScreen();
    EXPECT_TRUE(Flags("console").Pinned);
}

TEST_F(DebugOverlayConsoleTest, AKeptConsoleHasNoActiveFieldWhilePlaying)
{
    Flags("console").Pinned = true;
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
    Flags("console").Pinned = true;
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
    Ids.push_back("Timing");
    PressToggleKey();
    Flags("timing").Open = true;
    DrawFrames();
    EXPECT_FALSE(RectOf("console").Overlaps(RectOf("timing")))
        << RectOf("console") << " and " << RectOf("timing");
    EXPECT_TRUE(IsOnScreen(RectOf("console"), Headless.Screen));
    EXPECT_TRUE(IsOnScreen(RectOf("timing"), Headless.Screen));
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
    Flags("kept").Open = true;
    Flags("other").Open = true;
    PressToggleKey();
    RightClickAt(EmptySpaceIn("kept"));
    ChooseKeepOnScreen();
    ASSERT_TRUE(Flags("kept").Pinned);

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
        EXPECT_FALSE(Flags("a").Pinned) << "the right click alone kept the window";
        ChooseKeepOnScreen();
        EXPECT_TRUE(Flags("a").Pinned);
        EXPECT_FALSE(MenuIsOpen());

        RightClickAt(at);
        EXPECT_TRUE(Flags("a").Pinned);
        ChooseKeepOnScreen();
        EXPECT_FALSE(Flags("a").Pinned) << "choosing it again does not undo it";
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
    EXPECT_FALSE(Flags("a").Pinned);

    RightClickAt(TitleBarOf("a"));
    ASSERT_TRUE(MenuIsOpen());
    EXPECT_TRUE(Headless.Input.HandleBack(true));
    DrawFrames();
    EXPECT_FALSE(MenuIsOpen());
    EXPECT_TRUE(Headless.Debug.IsOpen());
    EXPECT_FALSE(Flags("a").Pinned);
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
    ASSERT_TRUE(Flags("a").Pinned);
    EXPECT_EQ(RectOf("a"), put);
    PressToggleKey();
    EXPECT_EQ(RectOf("a"), put);
    PressToggleKey();
    EXPECT_EQ(RectOf("a"), put);
}

TEST_F(DebugOverlayViewTest, TheToolbarSaysWhetherTheGameIsPausedAndWhatIsKeptOnScreen)
{
    AddPanel("kept");
    Flags("kept").Pinned = true;
    PressToggleKey();
    EXPECT_NE(TextDrawn().find("kept *"), std::string::npos) << TextDrawn();
    EXPECT_NE(TextDrawn().find("Live"), std::string::npos) << TextDrawn();

    Headless.GamePaused = true;
    EXPECT_NE(TextDrawn().find("Paused"), std::string::npos) << TextDrawn();
    EXPECT_EQ(TextDrawn().find("Live"), std::string::npos) << TextDrawn();
}

TEST_F(DebugOverlayViewTest, AClosedOverlayGivesImGuiNoWork)
{
    AddPanel("other");
    Flags("other").Open = true;
    PressToggleKey();
    PressToggleKey();
    const int frames = ImGui::GetFrameCount();
    DrawFrames(3);
    EXPECT_EQ(ImGui::GetFrameCount(), frames);
}

TEST_F(DebugOverlayViewTest, TheGameGetsAClickAndAKeyOverAWindowKeptOnScreen)
{
    CountingPanel& kept = AddPanel("kept");
    Flags("kept") = { .Open = true, .Pinned = true };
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
    Flags("kept") = { .Open = true, .Pinned = true };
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
}

TEST_F(DebugOverlayViewTest, AChangedTitleKeepsTheWindow)
{
    CountingPanel& panel = AddPanel("a");
    AddPanel("b");
    Flags("b").Open = true;
    Flags("a").Open = true;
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

TEST_F(DebugOverlayViewTest, ASecondPanelWithTheSameIdIsLeftOut)
{
    CapturedLog& log = Headless.Logging.AddSink<CapturedLog>();
    CountingPanel& first = AddPanel("same");
    Flags("same").Open = true;
    Headless.View.AddPanel(std::make_unique<CountingPanel>("same"));
    EXPECT_EQ(log.Count(LogLevel::Error, "same"), 1u);

    PressToggleKey();
    EXPECT_TRUE(Shows(first));
    EXPECT_TRUE(Flags("same").Open) << "the refused panel reset the first one's window";
}

TEST_F(DebugOverlayViewTest, ACollapsedWindowKeepsItsSize)
{
    CountingPanel& panel = AddPanel("a");
    PressToggleKey();
    ClickToggle("a");
    const Rect2d open = RectOf("a");
    const ImVec2 collapseButton{ open.Min().X + 12.0f, open.Min().Y + 9.0f };
    ClickAt(collapseButton);
    ASSERT_FALSE(Shows(panel));

    ClickToggle("a");
    ClickToggle("a");
    ClickAt(collapseButton);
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
