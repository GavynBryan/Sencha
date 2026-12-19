#include <platform/SdlVideoService.h>

#include <SDL3/SDL.h>

namespace
{
    void SetPointerDefaults()
    {
        // The click that focuses a window also acts in it, so moving between two
        // of Kyusu's windows does not take two clicks.
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        // Whoever wants the pointer beyond its window captures it; a press alone
        // must not, or a drag never reaches the other windows it passes over.
        SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "0");
    }
}

SdlVideoService::SdlVideoService(LoggingProvider& logging)
    : Log(logging.GetLogger<SdlVideoService>())
{
    SetPointerDefaults();

    if (SDL_WasInit(SDL_INIT_VIDEO) != 0)
    {
        Initialized = true;
        Log.Info("SDL video subsystem already initialized");
        return;
    }

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
    {
        Log.Error("SDL video init failed: {}", SDL_GetError());
        return;
    }

    Initialized = true;
    OwnsVideoSubsystem = true;
    Log.Info("SDL video subsystem initialized");
}

SdlVideoService::~SdlVideoService()
{
    if (OwnsVideoSubsystem)
    {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        Log.Info("SDL video subsystem shut down");
    }
}
