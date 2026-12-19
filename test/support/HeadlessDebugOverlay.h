#pragma once

#include <core/logging/LogHistory.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugOverlayInput.h>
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

// The debug overlay's input over a real ImGui context, with no renderer.
struct HeadlessDebugOverlay
{
    explicit HeadlessDebugOverlay(SDL_Window* window = nullptr)
        : ImGuiInput(window, TextInput)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        // ImGui will not begin a frame before its font atlas is built.
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    }

    template <typename DrawPanels>
    void DrawFrame(DrawPanels drawPanels)
    {
        if (Input.Mode() == DebugOverlayMode::Hidden)
            return;
        ImGuiInput.BeginFrame({ .Window = { 640, 480 }, .Target = { 640, 480 }, .DeltaSeconds = 1.0f / 60.0f });
        drawPanels();
        ImGui::Render();
        ImGuiInput.ApplyPointerShapeAndTextInput();
    }

    LoggingProvider Logging;
    LogHistory History;
    DebugService Debug{ Logging, History };
    WindowTextInput TextInput;
    ScopedImGuiContext Context;
    ImGuiSdlInput ImGuiInput;
    DebugOverlayInput Input{ Debug, ImGuiInput };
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
