#include <platform/WindowTextInput.h>

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <ranges>

namespace
{
bool SameCaret(const std::optional<SDL_Rect>& a, const std::optional<SDL_Rect>& b)
{
    if (!a.has_value() || !b.has_value())
        return a.has_value() == b.has_value();
    return SDL_RectsEqual(&*a, &*b);
}

void PlaceCandidatesAt(SDL_Window* window, const std::optional<SDL_Rect>& caret)
{
    SDL_SetTextInputArea(window, caret.has_value() ? &*caret : nullptr, 0);
}
} // namespace

void WindowTextInput::Hold(SDL_Window* window, TextInputHolder holder, const std::optional<SDL_Rect>& caret)
{
    if (window == nullptr)
        return;

    // Asked every frame by a holder that polls its field, so nothing new is told
    // to the platform.
    const TextInputHold* const latest = LatestHoldOn(window);
    if (latest != nullptr && latest->Holder == holder && SameCaret(latest->Caret, caret))
        return;

    const bool wasHeld = latest != nullptr;
    RemoveHold(window, holder);
    Holds.push_back({ window, holder, caret });
    PlaceCandidatesAt(window, caret);
    if (!wasHeld)
        SDL_StartTextInput(window);
}

void WindowTextInput::Release(SDL_Window* window, TextInputHolder holder)
{
    if (!RemoveHold(window, holder))
        return;
    if (const TextInputHold* const latest = LatestHoldOn(window))
        PlaceCandidatesAt(window, latest->Caret);
    else
        SDL_StopTextInput(window);
}

const WindowTextInput::TextInputHold* WindowTextInput::LatestHoldOn(SDL_Window* window) const
{
    const auto newestFirst = std::views::reverse(Holds);
    const auto found = std::ranges::find(newestFirst, window, &TextInputHold::Window);
    return found != newestFirst.end() ? &*found : nullptr;
}

bool WindowTextInput::RemoveHold(SDL_Window* window, TextInputHolder holder)
{
    return std::erase_if(Holds, [&](const TextInputHold& hold) {
        return hold.Window == window && hold.Holder == holder;
    }) != 0;
}
