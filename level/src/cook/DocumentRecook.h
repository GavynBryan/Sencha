#pragma once

#include "CookProfile.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class LoggingProvider;
struct RuntimeAssets;

// Each with the settings of the profile in `profiles` it was last cooked with, or of the default
// when that is gone, and with every output it has made anew.
// Owner thread: a cook collects its input through the asset system.
[[nodiscard]] std::vector<std::string> RecookComposedDependents(std::span<const std::string> savedAssetPaths,
                                                                std::span<const std::filesystem::path> contentRoots,
                                                                const std::filesystem::path& assetsRoot,
                                                                std::span<const CookProfile> profiles,
                                                                std::string_view defaultProfile,
                                                                LoggingProvider& logging,
                                                                RuntimeAssets* assets = nullptr);
