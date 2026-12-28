#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

class AssetKindRegistry;
class AssetRegistry;
class LoggingProvider;
struct RuntimeAssets;

struct ContentMountResult
{
    // Why nothing was mounted, which is logged. Empty when the root was mounted.
    std::string Error;
    std::size_t Assets = 0;
    // The assets among them in a format this build does not read. Each is registered,
    // so that loading it says what is wrong with it.
    std::vector<std::string> Unreadable;
};

// Mounts a content root (assets/runtime/ContentRoot.h) over those already mounted:
// registers what it lists, of the kinds the stack knows, and reads no asset. Mounting a
// root again brings its records up to date and drops none.
ContentMountResult MountContentRoot(const std::filesystem::path& root, RuntimeAssets& assets);
// The same, for a host that composes no RuntimeAssets.
ContentMountResult MountContentRoot(const std::filesystem::path& root, AssetRegistry& registry,
                                    const AssetKindRegistry& kinds, LoggingProvider& logging);
