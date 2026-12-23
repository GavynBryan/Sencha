#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

class Logger;

// Deletes what world cooks published into `root` and no published world loads any more: the copies of zones cooked
// again since, and all there is of a world that none of the project's content roots holds. Says how many files.
// Only while nobody else has the project open. Docs: docs/assets/pipeline.md, "What is deleted, and when".
std::size_t ClearOldWorldCopies(const std::filesystem::path& root, std::span<const std::filesystem::path> contentRoots,
                                Logger& log);
