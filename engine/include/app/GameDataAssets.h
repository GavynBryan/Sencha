#pragma once

#include <string>
#include <vector>

class Game;
class Logger;
struct RuntimeAssets;

// Binds a module's structured data registrations into one concrete asset host.
// Register runs the game's hook and records what it added; Unregister takes
// exactly that back out. The caller owns ordering and must unregister before
// the module is unmapped or the RuntimeAssets instance is destroyed.
//
// A type whose values are still resident cannot go: Unregister keeps it, and
// its schema, for a later call, says so, and returns the names.
void RegisterGameDataAssets(Game& game, RuntimeAssets& assets);
std::vector<std::string> UnregisterGameDataAssets(RuntimeAssets& assets, const Logger& log);
