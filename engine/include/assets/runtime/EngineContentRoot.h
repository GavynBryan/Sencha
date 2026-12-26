#pragma once

#include <filesystem>

// Where Sencha keeps what it ships: share/sencha beside the folder the engine's library is
// in, which is one rule for a build tree, an installed SDK and a packaged game.
[[nodiscard]] std::filesystem::path ShippedFolder();

// The engine's own content root: what SENCHA_ENGINE_CONTENT names, taken as given, else the
// package in ShippedFolder(). Nothing here asks whether it exists; mounting it does.
[[nodiscard]] std::filesystem::path EngineContentRoot();
