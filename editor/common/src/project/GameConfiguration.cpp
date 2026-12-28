#include "project/GameConfiguration.h"

#include <app/Game.h>
#include <app/GameContexts.h>

EngineConfig GameConfigurationOf(Game* module)
{
    EngineConfig config;
    GameConfigureContext context{ config };
    if (module != nullptr)
        module->OnConfigure(context);
    return config;
}
