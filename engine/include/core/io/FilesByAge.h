#pragma once

#include <filesystem>
#include <functional>
#include <vector>

// The files of `folder` that `isWanted` answers true for, the last written first; none for a folder that cannot be read.
[[nodiscard]] std::vector<std::filesystem::path>
FilesNewestFirst(const std::filesystem::path& folder, const std::function<bool(const std::filesystem::path&)>& isWanted);
