#pragma once

#include <SDL3/SDL.h>

#include <stdexcept>

// A real SDL window on SDL's dummy video driver: kept in memory only, so a test
// can read back what SDL was told without a desktop.
class HeadlessWindow
{
public:
    HeadlessWindow()
    {
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());
        Window = SDL_CreateWindow("headless", 640, 480, SDL_WINDOW_HIDDEN);
    }

    ~HeadlessWindow()
    {
        SDL_DestroyWindow(Window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }

    HeadlessWindow(const HeadlessWindow&) = delete;
    HeadlessWindow& operator=(const HeadlessWindow&) = delete;

    [[nodiscard]] SDL_Window* Handle() const { return Window; }

private:
    SDL_Window* Window = nullptr;
};
