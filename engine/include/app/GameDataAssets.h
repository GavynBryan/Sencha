#pragma once

class Game;
struct RuntimeAssets;

// Binds a module's structured data registrations into one concrete asset host.
// Register runs the game's hook and records what it added; Unregister takes
// exactly that back out. The caller owns ordering and must unregister before
// the module is unmapped or the RuntimeAssets instance is destroyed.
void RegisterGameDataAssets(Game& game, RuntimeAssets& assets);
void UnregisterGameDataAssets(RuntimeAssets& assets);
