#pragma once

#include <core/io/FileLock.h>

#include <filesystem>
#include <span>
#include <vector>

class Logger;

// Clears what earlier cooks left in each root's cooked folder, unless another
// editor or cook holds it, then holds it for as long as the result lives.
// Call it before the content is mounted, with every root the project has.
[[nodiscard]] std::vector<FileLock> ClearAndHoldCookedFolders(std::span<const std::filesystem::path> contentRoots, Logger& log);
