#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

class Logger;

// Deletes the copies of zones that world cooks published into `root` and that no world published there loads, and
// says how many files. Only while nobody else has the project open. Docs: docs/assets/pipeline.md, "What is deleted, and when".
std::size_t ClearOldWorldCopies(const std::filesystem::path& root, std::span<const std::filesystem::path> contentRoots,
                                Logger& log);
