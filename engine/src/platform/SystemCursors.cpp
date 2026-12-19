#include <platform/SystemCursors.h>

#include <SDL3/SDL_init.h>

#include <cstddef>

SystemCursors::~SystemCursors()
{
    for (SDL_Cursor* cursor : Made)
        if (cursor != nullptr)
            SDL_DestroyCursor(cursor);
}

SDL_Cursor* SystemCursors::CursorOf(SDL_SystemCursor shape)
{
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0)
        return nullptr;
    SDL_Cursor*& cursor = Made[static_cast<std::size_t>(shape)];
    if (cursor == nullptr)
        cursor = SDL_CreateSystemCursor(shape);
    return cursor;
}
