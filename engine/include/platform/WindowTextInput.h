#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <SDL3/SDL_rect.h>

struct SDL_Window;

enum class TextInputHolder : std::uint8_t
{
    AuthoredUi,
    DebugOverlay,
};

// The one caller of SDL's text input, which is a single switch per window.
// A window has text input while anyone holds it, so one holder letting go never
// silences another (docs/debug/overlay.md).
class WindowTextInput
{
public:
    // Turns text input on in `window` for `holder`, or moves the caret of a
    // hold it already has. `caret` is in window points; the input method puts
    // its candidates beside the caret of whoever asked last.
    // A null window has no text input to turn on.
    void Hold(SDL_Window* window, TextInputHolder holder, const std::optional<SDL_Rect>& caret);
    void Release(SDL_Window* window, TextInputHolder holder);

private:
    struct TextInputHold
    {
        SDL_Window* Window = nullptr;
        TextInputHolder Holder = TextInputHolder::AuthoredUi;
        std::optional<SDL_Rect> Caret;
    };

    [[nodiscard]] const TextInputHold* LatestHoldOn(SDL_Window* window) const;
    bool RemoveHold(SDL_Window* window, TextInputHolder holder);

    // In the order they were asked for.
    std::vector<TextInputHold> Holds;
};
