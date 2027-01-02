#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

// Where an SDK or a build tree keeps what Sencha ships: share/sencha beside the folder the
// engine's library is in.
[[nodiscard]] std::filesystem::path ShippedFolder();

// The engine's own content root: what SENCHA_ENGINE_CONTENT names, taken as given, else the
// package beside the engine's library, as a shipped game has it, else the one in ShippedFolder().
[[nodiscard]] std::filesystem::path EngineContentRoot();

// What a game with these content roots mounts, in order: the engine's, then its own. Each may
// replace what those before it hold.
[[nodiscard]] std::vector<std::filesystem::path> RootsAGameMounts(std::span<const std::string> own);
