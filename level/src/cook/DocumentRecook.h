#pragma once

#include "CookProfile.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class LoggingProvider;
struct RuntimeAssets;

// Recooks every scene cooked by itself that read one of the saved assets, and returns the sources
// it tried. Each keeps the profile it was last cooked with, or takes the default when that is gone,
// and has every output made anew.
// Owner thread: a cook collects its input through the asset system.
[[nodiscard]] std::vector<std::string> RecookComposedDependents(std::span<const std::string> savedAssetPaths,
                                                                std::span<const std::filesystem::path> contentRoots,
                                                                const std::filesystem::path& assetsRoot,
                                                                std::span<const CookProfile> profiles,
                                                                std::string_view defaultProfile,
                                                                LoggingProvider& logging,
                                                                RuntimeAssets* assets = nullptr);
