#pragma once

#include <string_view>

// Runs the game launch.json beside the executable describes, and returns what the process should.
// `build` is the executable's own (docs/gameplay/launch.md, "A game's own executable").
int RunShippedGame(std::string_view build, int argc, char** argv);
