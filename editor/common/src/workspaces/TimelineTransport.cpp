#include "workspaces/TimelineTransport.h"

#include "actions/ActionOffer.h"

#include <SDL3/SDL_keycode.h>

#include <utility>

void OfferTimelineTransport(ActionCatalog& catalog, ActionContext& context, TimelineTransport transport)
{
    const auto offer = [&](const char* id, const char* label, SDL_Keycode key, ActionBinding deed) {
        if (!deed.Invoke)
            return;
        deed.Enabled = [hasClock = transport.HasClock, enabled = std::move(deed.Enabled)] {
            return hasClock() && (!enabled || enabled());
        };
        OfferAction(catalog, context,
                    { .Id = id, .Label = label, .Category = "Timeline", .DefaultChords = { { key, {} } } },
                    std::move(deed));
    };
    offer("timeline.play", "Play", SDLK_SPACE, std::move(transport.Play));
    offer("timeline.restart", "Restart", SDLK_HOME, std::move(transport.Restart));
    offer("timeline.step_back", "Step Back", SDLK_COMMA, std::move(transport.StepBack));
    offer("timeline.step_forward", "Step Forward", SDLK_PERIOD, std::move(transport.StepForward));
    offer("timeline.loop", "Loop", SDLK_L, std::move(transport.Loop));
    offer("timeline.slower", "Slower", SDLK_LEFTBRACKET, std::move(transport.Slower));
    offer("timeline.faster", "Faster", SDLK_RIGHTBRACKET, std::move(transport.Faster));
    offer("timeline.live", "Back to Live", SDLK_END, std::move(transport.GoLive));
}
