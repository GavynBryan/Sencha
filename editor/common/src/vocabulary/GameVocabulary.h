#pragma once

#include <functional>

class Game;
class World;

// Gives a World of the editor's own the components of a loaded game module and the names it declares, after the
// engine's and before anything is in it. Empty without a module.
[[nodiscard]] std::function<void(World&)> GameVocabularyOf(Game* module);
