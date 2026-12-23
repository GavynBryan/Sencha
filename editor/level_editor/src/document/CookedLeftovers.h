#pragma once

#include <core/io/FileLock.h>

#include <filesystem>
#include <span>
#include <vector>

class Logger;

// Clears what earlier cooks left in each root's cooked folder, then holds the
// folder in use for as long as what it returns lives. For when a project is
// opened, before its content is mounted. A folder another editor or cook has in
// use is not cleared, and a file no cook recorded is never deleted.
[[nodiscard]] std::vector<FileLock> OpenCookedFolders(std::span<const std::filesystem::path> contentRoots, Logger& log);
