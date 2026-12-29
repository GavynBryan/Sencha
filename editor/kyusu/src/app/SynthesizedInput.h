#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

class ConsoleRegistry;

//=============================================================================
// SynthesizedInput
// Platform events a script asks for, pushed into the platform queue at the frame
// it names, so an unattended run passes through every layer a real event does.
//=============================================================================
class SynthesizedInput
{
public:
    ~SynthesizedInput();

    // `window` answers the id of the window the events are for.
    void Register(ConsoleRegistry& registry, std::function<std::uint32_t()> window);

    // Once per frame, before the platform's events are read: pushes what is due.
    void Advance();

private:
    void RegisterKeys(ConsoleRegistry& registry, const std::function<std::uint32_t()>& window);
    void RegisterPointer(ConsoleRegistry& registry, const std::function<std::uint32_t()>& window);
    static bool SDLCALL OnlyScripted(void* self, SDL_Event* event);

    struct Pending
    {
        std::uint64_t AtFrame = 0;
        SDL_Event Event{};
    };

    std::vector<Pending> Queue;
    // What a drop's or typed text's event points at, for as long as the platform may read it.
    std::deque<std::string> PointedAt;
    std::uint64_t Frame = 0;
    float PointerX = 0.0f;
    float PointerY = 0.0f;
    SDL_Keymod Modifiers = SDL_KMOD_NONE;
    SDL_MouseButtonFlags Buttons = 0;
    bool Exclusive = false;
    bool Pushing = false;
};
