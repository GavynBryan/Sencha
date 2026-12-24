#pragma once

#include <filesystem>
#include <functional>
#include <string_view>
#include <system_error>

// What the cook writes for a content root, in the root itself (docs/assets/pipeline.md, Decision B).
inline constexpr std::string_view kCookedCacheDirName = ".cooked";

// A folder whose name begins with a dot holds no content -- the cook's cache,
// the project's trash, version control -- and no walk over content enters it.
[[nodiscard]] bool IsHiddenContentFolder(const std::filesystem::path& folder);

// Visits every file under `root` outside its hidden folders. The error is the one
// that ended the walk early, when something under `root` could not be listed.
[[nodiscard]] std::error_code VisitContentFiles(const std::filesystem::path& root,
                                                const std::function<void(const std::filesystem::path&)>& visit);
