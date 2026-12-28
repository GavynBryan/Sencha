#pragma once

#include <core/config/EngineConfig.h>

class Game;

// What the game asks for in its OnConfigure, for an editor that never runs the game. The defaults without a module.
[[nodiscard]] EngineConfig GameConfigurationOf(Game* module);
