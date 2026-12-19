#pragma once

#include <core/logging/LogHistory.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugOverlayInput.h>
#include <debug/DebugOverlayStyle.h>
#include <debug/DebugOverlayView.h>
#include <debug/DebugService.h>
#include <debug/ImGuiSdlInput.h>
#include <platform/WindowTextInput.h>

#include <SDL3/SDL_events.h>
#include <imgui.h>

#include <cstdint>

struct ScopedImGuiContext
{
    ScopedImGuiContext() { ImGui::CreateContext(); }
    ~ScopedImGuiContext() { ImGui::DestroyContext(); }
    ScopedImGuiContext(const ScopedImGuiContext&) = delete;
    ScopedImGuiContext& operator=(const ScopedImGuiContext&) = delete;
};

// The debug overlay over a real ImGui context, with no renderer.
struct HeadlessDebugOverlay
{
    explicit HeadlessDebugOverlay(SDL_Window* window = nullptr, int uiScale = 1)
        : ImGuiInput(window, TextInput)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        ApplyDebugOverlayStyle(uiScale);
        // ImGui will not begin a frame before its font atlas is built.
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    }

    // `drawWindows` takes the place of the overlay's own toolbar and windows.
    template <typename DrawWindows>
    void DrawFrame(DrawWindows drawWindows)
    {
        if (!Input.BeginFrame({ .Window = Screen,
                                .Target = { Screen.Width, Screen.Height },
                                .DeltaSeconds = 1.0f / 60.0f }))
            return;
        drawWindows();
        Input.EndFrame();
    }

    void DrawFrame()
    {
        DrawFrame([this] { View.Draw({ .Mode = Input.Mode(), .GamePaused = GamePaused }); });
    }

    WindowExtent Screen{ 640, 480 };
    bool GamePaused = false;

    LoggingProvider Logging;
    LogHistory History;
    DebugService Debug{ Logging, History };
    WindowTextInput TextInput;
    ScopedImGuiContext Context;
    ImGuiSdlInput ImGuiInput;
    DebugOverlayView View{ Debug, Logging.GetLogger<DebugOverlayView>() };
    DebugOverlayInput Input{ Debug, View.Windows(), ImGuiInput };
};

inline SDL_Event KeyEvent(std::uint32_t type, std::uint32_t window, SDL_Scancode scancode, SDL_Keycode key)
{
    SDL_Event event{};
    event.type = type;
    event.key.windowID = window;
    event.key.scancode = scancode;
    event.key.key = key;
    return event;
}

inline SDL_Event OverlayToggleKey(std::uint32_t type, std::uint32_t window)
{
    return KeyEvent(type, window, SDL_SCANCODE_GRAVE, SDLK_GRAVE);
}

inline SDL_Event MouseButtonEvent(std::uint32_t type, std::uint32_t window, std::uint8_t button, ImVec2 at)
{
    SDL_Event event{};
    event.type = type;
    event.button.windowID = window;
    event.button.button = button;
    event.button.x = at.x;
    event.button.y = at.y;
    return event;
}

inline SDL_Event MouseMotionEvent(std::uint32_t window, ImVec2 to)
{
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.windowID = window;
    event.motion.x = to.x;
    event.motion.y = to.y;
    return event;
}

// `text` is not copied.
inline SDL_Event TextEvent(std::uint32_t window, const char* text)
{
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = window;
    event.text.text = text;
    return event;
}
