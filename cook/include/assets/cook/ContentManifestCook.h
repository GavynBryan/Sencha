#pragma once

#include <core/assets/ContentManifest.h>

#include <filesystem>
#include <optional>
#include <vector>

class Logger;

// Every asset a content root holds: the authored files a runtime reads as they
// are, what the cooked index names, and what lies in the cook cache that no
// source accounts for. Where an authored file and a cooked one share a path, the
// authored one is listed. Nothing, once logged, when the root cannot be listed.
[[nodiscard]] std::optional<std::vector<ContentManifestEntry>> ListContent(const std::filesystem::path& contentRoot,
                                                                           Logger& log);

// Writes the root's manifest as the root is now, and leaves the file alone when it
// says so already. Called after anything that changes what a root holds: a mount
// sees nothing that is not listed. False, once logged, when it could not.
bool RefreshContentManifest(const std::filesystem::path& contentRoot, Logger& log);
