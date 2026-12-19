#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_video.h>

enum class TextInputHolder : std::uint8_t
{
    AuthoredUi,
    DebugOverlay,
};

// The only code that turns SDL's text input on and off, which is one switch per
// window. A window has text input while anyone holds it, so one holder letting go
// never silences another (docs/debug/overlay.md).
class WindowTextInput
{
public:
    // Turns text input on in `window` for `holder`, or moves the caret of a
    // hold it already has. The input method puts its candidates beside the caret
    // of whoever asked last: in window points, or none when it is not known.
    // Window 0 is no window, and has no text input to turn on.
    void Hold(SDL_WindowID window, TextInputHolder holder, const std::optional<SDL_Rect>& caret);
    void Release(SDL_WindowID window, TextInputHolder holder);

private:
    struct TextInputHold
    {
        // SDL never gives an id out twice, so a destroyed window's hold cannot
        // be taken for a later window's.
        SDL_WindowID Window = 0;
        TextInputHolder Holder = TextInputHolder::AuthoredUi;
        std::optional<SDL_Rect> Caret;
    };

    [[nodiscard]] const TextInputHold* LatestHoldOn(SDL_WindowID window) const;
    bool RemoveHold(SDL_WindowID window, TextInputHolder holder);

    // Whoever asked last is at the back.
    std::vector<TextInputHold> Holds;
};
