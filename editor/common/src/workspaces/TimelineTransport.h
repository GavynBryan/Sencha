#pragma once

#include "actions/ActionContext.h"

#include <functional>

class ActionCatalog;

// What works a workspace's clock, as the deck's buttons and the keys reach it. A part without a deed is not offered.
struct TimelineTransport
{
    // Whether there is a clock to work.
    std::function<bool()> HasClock;
    // Checked while it plays.
    ActionBinding Play;
    ActionBinding Restart;
    ActionBinding StepBack;
    ActionBinding StepForward;
    ActionBinding Slower;
    ActionBinding Faster;
    ActionBinding Loop = {};
    ActionBinding GoLive = {};
};

void OfferTimelineTransport(ActionCatalog& catalog, ActionContext& context, TimelineTransport transport);
