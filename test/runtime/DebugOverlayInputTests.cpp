#include <gtest/gtest.h>

#include "HeadlessWindow.h"

#include <core/logging/LogHistory.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugOverlayInput.h>
#include <debug/DebugService.h>
#include <debug/ImGuiSdlInput.h>
#include <input/InputFrame.h>
#include <input/PlatformEventRouter.h>
#include <platform/WindowTextInput.h>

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
    SDL_Event event{};
    event.type = type;
    event.button.windowID = kWindow;
    event.button.button = button;
    event.button.x = at.x;
    event.button.y = at.y;
    return event;
}

SDL_Event ToggleKey(std::uint32_t type)
{
    SDL_Event event{};
    event.type = type;
    event.key.windowID = kWindow;
    event.key.scancode = SDL_SCANCODE_GRAVE;
    event.key.key = SDLK_GRAVE;
    return event;
}

SDL_Event TypedText(const char* text)
{
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = kWindow;
    event.text.text = text;
    return event;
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

    int Presses = 0;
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
        ImGui::End();
    }
};

class DebugOverlayInputTest : public testing::Test
{
protected:
    explicit DebugOverlayInputTest(SDL_Window* window = nullptr)
        : ImGuiInput(window, TextInput)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        // ImGui will not begin a frame before its font atlas is built.
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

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
        if (Overlay.Mode() == DebugOverlayMode::Hidden)
            return;
        ImGuiInput.BeginFrame({ .Window = { 640, 480 }, .Target = { 640, 480 }, .DeltaSeconds = 1.0f / 60.0f });
        Panel.Draw();
        ImGui::Render();
        ImGuiInput.ApplyPointerShapeAndTextInput();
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

    static bool ImGuiHasAButtonDown()
    {
        return std::ranges::any_of(ImGui::GetIO().MouseDown, [](bool down) { return down; });
    }

    struct ScopedImGuiContext
    {
        ScopedImGuiContext() { ImGui::CreateContext(); }
        ~ScopedImGuiContext() { ImGui::DestroyContext(); }
    };

    LoggingProvider Logging;
    LogHistory History;
    DebugService Debug{ Logging, History };
    WindowTextInput TextInput;
    ScopedImGuiContext Context;
    ImGuiSdlInput ImGuiInput;
    DebugOverlayInput Overlay{ Debug, ImGuiInput };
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

TEST_F(DebugOverlayInputTest, ClosingClosesAnOpenPopup)
{
    Debug.Open();
    Pump({});
    ImGuiInput.BeginFrame({ .Window = { 640, 480 }, .Target = { 640, 480 }, .DeltaSeconds = 1.0f / 60.0f });
    ImGui::OpenPopup("menu");
    if (ImGui::BeginPopup("menu"))
        ImGui::EndPopup();
    ASSERT_TRUE(ImGui::IsPopupOpen("menu"));
    ImGui::Render();

    Pump({ ToggleKey(SDL_EVENT_KEY_DOWN) });
    EXPECT_TRUE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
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
