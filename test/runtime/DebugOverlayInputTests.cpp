#include <gtest/gtest.h>

#include "HeadlessDebugOverlay.h"
#include "HeadlessWindow.h"

#include <input/InputFrame.h>
#include <input/PlatformEventRouter.h>

#include <SDL3/SDL_events.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdint>
#include <vector>

// The overlay's input as the engine wires it, routed by the real
// PlatformEventRouter into a real ImGui context, with no window or renderer.

namespace
{
constexpr std::uint32_t kWindow = 1;

SDL_Event MouseButton(std::uint32_t type, std::uint8_t button, ImVec2 at = { 300.0f, 300.0f })
{
    return MouseButtonEvent(type, kWindow, button, at);
}

SDL_Event ToggleKey(std::uint32_t type)
{
    return OverlayToggleKey(type, kWindow);
}

SDL_Event EscapeKey(std::uint32_t type)
{
    return KeyEvent(type, kWindow, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
}

SDL_Event TypedText(const char* text)
{
    return TextEvent(kWindow, text);
}

SDL_Event WindowHidden()
{
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_HIDDEN;
    event.window.windowID = kWindow;
    return event;
}

// A window with one button and one text field, at fixed places.
struct TestPanel
{
    static constexpr ImVec2 kButtonCentre{ 60.0f, 55.0f };
    static constexpr ImVec2 kFieldCentre{ 60.0f, 105.0f };

    static constexpr const char* kPopup = "menu";

    int Presses = 0;
    bool OpensPopup = false;
    bool PopupWasDrawn = false;
    char Field[64] = {};

    void Draw()
    {
        ImGui::SetNextWindowPos({ 0.0f, 0.0f });
        ImGui::SetNextWindowSize({ 200.0f, 200.0f });
        ImGui::Begin("Panel");
        ImGui::SetCursorPos({ 10.0f, 40.0f });
        if (ImGui::Button("Press", { 100.0f, 30.0f }))
            ++Presses;
        ImGui::SetCursorPos({ 10.0f, 95.0f });
        ImGui::SetNextItemWidth(150.0f);
        ImGui::InputText("##field", Field, sizeof(Field));
        DrawPopup();
        ImGui::End();
    }

    void DrawPopup()
    {
        if (OpensPopup)
            ImGui::OpenPopup(kPopup);
        OpensPopup = false;
        PopupWasDrawn = ImGui::BeginPopup(kPopup);
        if (PopupWasDrawn)
            ImGui::EndPopup();
    }
};

class DebugOverlayInputTest : public testing::Test
{
protected:
    explicit DebugOverlayInputTest(SDL_Window* window = nullptr)
        : Headless(window)
    {
        Router.AddConsumer(
            "debug_overlay", [this](const SDL_Event& event) { return Overlay.HandleEvent(event); },
            [this](std::uint32_t) { Overlay.EndPointerGesture(); });
    }

    // One frame's worth of events, as the platform phase delivers them. Returns
    // how many the application was left with.
    int Pump(const std::vector<SDL_Event>& events)
    {
        int unclaimed = 0;
        for (const SDL_Event& event : events)
            if (!Router.Route(event, InputSnapshot, nullptr))
                ++unclaimed;
        Overlay.EndEventPump();
        return unclaimed;
    }

    void DrawFrame()
    {
        Headless.DrawFrame([this] { Panel.Draw(); });
    }

    // Two frames, because ImGui ignores a click on a window's first item in the
    // frame after that window appears.
    void OpenAndDraw()
    {
        Debug.Open();
        Pump({});
        DrawFrame();
        DrawFrame();
    }

    void ClickAt(ImVec2 at)
    {
        Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, at) });
        DrawFrame();
        Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, at) });
        DrawFrame();
        DrawFrame();
    }

    void OpenWithPopup()
    {
        OpenAndDraw();
        Panel.OpensPopup = true;
        DrawFrame();
        ASSERT_TRUE(Panel.PopupWasDrawn);
    }

    // In the engine's order: the key arrives as an event, then as the Back
    // action, and ImGui reads it when the frame is drawn. True if the overlay
    // took the action.
    bool PressEscape()
    {
        Pump({ EscapeKey(SDL_EVENT_KEY_DOWN) });
        const bool taken = Overlay.HandleBack(true);
        DrawFrame();
        Pump({ EscapeKey(SDL_EVENT_KEY_UP) });
        DrawFrame();
        return taken;
    }

    static bool ImGuiHasAButtonDown()
    {
        return std::ranges::any_of(ImGui::GetIO().MouseDown, [](bool down) { return down; });
    }

    HeadlessDebugOverlay Headless;
    DebugService& Debug = Headless.Debug;
    WindowTextInput& TextInput = Headless.TextInput;
    DebugOverlayInput& Overlay = Headless.Input;
    PlatformEventRouter Router;
    InputFrame InputSnapshot;
    TestPanel Panel;
};

class DebugOverlayClosedClickTest : public DebugOverlayInputTest, public testing::WithParamInterface<std::uint8_t>
{
};

// A base, so the window exists before the fixture that is built on it.
struct OwnsHeadlessWindow
{
    HeadlessWindow Native;
};

class DebugOverlayTextInputTest : protected OwnsHeadlessWindow, public DebugOverlayInputTest
{
protected:
    DebugOverlayTextInputTest()
        : DebugOverlayInputTest(Native.Handle())
    {
    }

    [[nodiscard]] bool WindowTakesText() const { return SDL_TextInputActive(Native.Handle()); }
};
} // namespace

TEST_P(DebugOverlayClosedClickTest, LeavesImGuiWithNoButtonDown)
{
    EXPECT_EQ(Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, GetParam()) }), 1);
    EXPECT_EQ(Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, GetParam()) }), 1);

    OpenAndDraw();
    EXPECT_FALSE(ImGuiHasAButtonDown()) << "ImGui heard the game's press and never its release";

    ClickAt(TestPanel::kButtonCentre);
    EXPECT_EQ(Panel.Presses, 1) << "the first click after opening was ignored";
}

INSTANTIATE_TEST_SUITE_P(EveryButton, DebugOverlayClosedClickTest,
                         testing::Values(SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE),
                         [](const testing::TestParamInfo<std::uint8_t>& button) {
                             return button.param == SDL_BUTTON_LEFT    ? "Left"
                                 : button.param == SDL_BUTTON_RIGHT ? "Right"
                                                                    : "Middle";
                         });

TEST_F(DebugOverlayInputTest, AClickLandsWithNoMotionBeforeIt)
{
    OpenAndDraw();
    ClickAt(TestPanel::kButtonCentre);
    EXPECT_EQ(Panel.Presses, 1);
}

TEST_F(DebugOverlayInputTest, AButtonHeldAcrossACloseIsUpWhenItOpensAgain)
{
    OpenAndDraw();
    Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, TestPanel::kButtonCentre) });
    DrawFrame();
    ASSERT_TRUE(ImGuiHasAButtonDown());

    Pump({ ToggleKey(SDL_EVENT_KEY_DOWN) });
    EXPECT_FALSE(ImGuiHasAButtonDown());
    EXPECT_EQ(Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, TestPanel::kButtonCentre) }), 0)
        << "the release belongs to whoever took the press";

    Pump({ ToggleKey(SDL_EVENT_KEY_DOWN) });
    DrawFrame();
    EXPECT_FALSE(ImGuiHasAButtonDown());
    EXPECT_EQ(Panel.Presses, 0) << "closing the overlay pressed the button that was held";
}

TEST_F(DebugOverlayInputTest, APressAndCloseInOneFrameLeavesNoButtonDown)
{
    OpenAndDraw();
    Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT), ToggleKey(SDL_EVENT_KEY_DOWN) });
    Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT), ToggleKey(SDL_EVENT_KEY_DOWN) });
    DrawFrame();
    EXPECT_FALSE(ImGuiHasAButtonDown());
}

TEST_F(DebugOverlayInputTest, ADragEndedByTheWindowHidingIsNotHeld)
{
    OpenAndDraw();
    Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT) });
    DrawFrame();
    ASSERT_TRUE(ImGuiHasAButtonDown());

    Pump({ WindowHidden() });
    DrawFrame();
    EXPECT_FALSE(ImGuiHasAButtonDown());
}

TEST_F(DebugOverlayInputTest, ClosingWithNoEventLetsGoToo)
{
    OpenAndDraw();
    ClickAt(TestPanel::kFieldCentre);
    ASSERT_TRUE(ImGui::IsAnyItemActive());

    // What console.open does from a command line.
    Debug.Close();
    Pump({});
    EXPECT_FALSE(ImGui::IsAnyItemActive());
}

TEST_F(DebugOverlayInputTest, EachClosingIsToldOnceWhateverClosedIt)
{
    int closings = 0;
    Overlay.SetOnClosed([&] { ++closings; });
    Pump({});
    DrawFrame();
    EXPECT_EQ(closings, 0) << "it was never open";

    OpenAndDraw();
    Pump({ ToggleKey(SDL_EVENT_KEY_DOWN) });
    Pump({ ToggleKey(SDL_EVENT_KEY_UP) });
    EXPECT_EQ(closings, 1);

    OpenAndDraw();
    EXPECT_TRUE(PressEscape());
    EXPECT_EQ(closings, 2);

    // What console.open does from a command line.
    OpenAndDraw();
    Debug.Close();
    Pump({});
    Pump({});
    EXPECT_EQ(closings, 3);
}

TEST_F(DebugOverlayInputTest, ClosingClosesAnOpenPopup)
{
    OpenWithPopup();
    Pump({ ToggleKey(SDL_EVENT_KEY_DOWN) });
    EXPECT_TRUE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
}

TEST_F(DebugOverlayInputTest, BackClosesTheOverlay)
{
    OpenAndDraw();
    EXPECT_TRUE(PressEscape());
    EXPECT_FALSE(Debug.IsOpen());
    EXPECT_FALSE(PressEscape()) << "a closed overlay took Back from the game";
}

TEST_F(DebugOverlayInputTest, BackClosesAPopupBeforeTheOverlay)
{
    OpenWithPopup();
    EXPECT_TRUE(PressEscape());
    EXPECT_TRUE(Debug.IsOpen());
    EXPECT_FALSE(Panel.PopupWasDrawn) << "ImGui left its popup open";

    EXPECT_TRUE(PressEscape());
    EXPECT_FALSE(Debug.IsOpen());
}

TEST_F(DebugOverlayInputTest, BackFromAGamepadClosesAPopupToo)
{
    OpenWithPopup();
    EXPECT_TRUE(Overlay.HandleBack(true));
    DrawFrame();
    EXPECT_TRUE(Debug.IsOpen());
    EXPECT_FALSE(Panel.PopupWasDrawn) << "with no key for ImGui to read, the popup stayed and kept taking Back";
}

TEST_F(DebugOverlayInputTest, BackFromATextFieldClosesTheOverlayAndKeepsTheText)
{
    OpenAndDraw();
    ClickAt(TestPanel::kFieldCentre);
    Pump({ TypedText("map") });
    DrawFrame();
    ASSERT_TRUE(ImGui::IsAnyItemActive());

    EXPECT_TRUE(PressEscape());
    EXPECT_FALSE(Debug.IsOpen());
    EXPECT_FALSE(ImGui::IsAnyItemActive());

    OpenAndDraw();
    EXPECT_STREQ(Panel.Field, "map");
}

TEST_F(DebugOverlayInputTest, BackInAnotherWindowLeavesTheOverlayOpen)
{
    OpenAndDraw();
    EXPECT_FALSE(Overlay.HandleBack(false));
    EXPECT_TRUE(Debug.IsOpen());
}

TEST_F(DebugOverlayInputTest, TheToggleKeysCharacterIsNeverTyped)
{
    OpenAndDraw();
    ClickAt(TestPanel::kFieldCentre);

    EXPECT_EQ(Pump({ ToggleKey(SDL_EVENT_KEY_DOWN), TypedText("`") }), 0)
        << "the closing press typed into whatever is under the overlay";
    EXPECT_EQ(Pump({ ToggleKey(SDL_EVENT_KEY_DOWN), TypedText("`") }), 0);
    DrawFrame();
    ClickAt(TestPanel::kFieldCentre);
    EXPECT_STREQ(Panel.Field, "");

    Pump({ TypedText("`") });
    DrawFrame();
    EXPECT_STREQ(Panel.Field, "`") << "a backtick typed on purpose is a character like any other";
}

TEST_F(DebugOverlayInputTest, OnlyAnOpenOverlayTakesKeysAndText)
{
    EXPECT_EQ(Pump({ TypedText("w") }), 1);
    Debug.Open();
    EXPECT_EQ(Pump({ TypedText("w") }), 0);
    EXPECT_EQ(Pump({ WindowHidden() }), 1) << "the window's own events are everyone's";
}

TEST_F(DebugOverlayInputTest, KeysAreNamedByTheirLabelAndPunctuationByItsPlace)
{
    Debug.Open();
    SDL_Event labelledZ{};
    labelledZ.type = SDL_EVENT_KEY_DOWN;
    labelledZ.key.windowID = kWindow;
    labelledZ.key.key = SDLK_Z;
    // Where a German keyboard has its Z.
    labelledZ.key.scancode = SDL_SCANCODE_Y;
    labelledZ.key.mod = SDL_KMOD_LCTRL;
    SDL_Event leftBracket = labelledZ;
    leftBracket.key.key = SDLK_UNKNOWN;
    leftBracket.key.scancode = SDL_SCANCODE_LEFTBRACKET;
    SDL_Event keypadSeven = labelledZ;
    keypadSeven.key.key = SDLK_KP_7;
    keypadSeven.key.scancode = SDL_SCANCODE_KP_7;

    Pump({ labelledZ, leftBracket, keypadSeven });
    DrawFrame();
    EXPECT_TRUE(ImGui::IsKeyDown(ImGuiKey_Z));
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_Y));
    EXPECT_TRUE(ImGui::GetIO().KeyCtrl);
    EXPECT_TRUE(ImGui::IsKeyDown(ImGuiKey_LeftBracket));
    EXPECT_TRUE(ImGui::IsKeyDown(ImGuiKey_Keypad7));
}

TEST_F(DebugOverlayTextInputTest, AMenuLosingItsFieldDoesNotSilenceTheConsole)
{
    TextInput.Hold(SDL_GetWindowID(Native.Handle()), TextInputHolder::AuthoredUi, SDL_Rect{ 1, 2, 3, 4 });
    OpenAndDraw();
    ClickAt(TestPanel::kFieldCentre);

    TextInput.Release(SDL_GetWindowID(Native.Handle()), TextInputHolder::AuthoredUi);
    DrawFrame();
    EXPECT_TRUE(WindowTakesText());
}

TEST_F(DebugOverlayTextInputTest, AFieldHasTextInputAgainEachTimeTheOverlayOpens)
{
    for (int opening = 0; opening < 3; ++opening)
    {
        OpenAndDraw();
        Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, TestPanel::kFieldCentre) });
        DrawFrame();
        DrawFrame();
        EXPECT_TRUE(WindowTakesText()) << "opening " << opening;

        Debug.Close();
        Pump({ MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, TestPanel::kFieldCentre) });
        EXPECT_FALSE(WindowTakesText()) << "a closed overlay kept the input method on";
    }
}
