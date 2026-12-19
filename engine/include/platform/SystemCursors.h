#pragma once

#include <array>

#include <SDL3/SDL_mouse.h>

// The desktop's own pointer shapes. Each is made the first time it is asked for
// and kept until this is destroyed, which must be before SDL's video shuts down.
class SystemCursors
{
public:
    SystemCursors() = default;
    ~SystemCursors();

    SystemCursors(const SystemCursors&) = delete;
    SystemCursors& operator=(const SystemCursors&) = delete;

    // Null where the platform has no such shape, or the process has no video.
    [[nodiscard]] SDL_Cursor* CursorOf(SDL_SystemCursor shape);

private:
    std::array<SDL_Cursor*, SDL_SYSTEM_CURSOR_COUNT> Made{};
};
