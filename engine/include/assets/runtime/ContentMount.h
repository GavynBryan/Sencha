#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

class AssetKindRegistry;
class AssetRegistry;
class LoggingProvider;
struct RuntimeAssets;

// A content root is an authored directory with a `.cooked` folder in it holding
// what the cook made, the root's manifest among it.
struct ContentRootPaths
{
    // The authored directory, as given.
    std::filesystem::path Authored;
    // Its cook cache, `Authored/.cooked`.
    std::filesystem::path Cooked;
};

[[nodiscard]] ContentRootPaths ResolveContentRoot(const std::filesystem::path& root);

struct ContentMountResult
{
    // Why nothing was mounted, which is logged. Empty when the root was mounted.
    std::string Error;
    std::size_t Assets = 0;
    // The assets among them in a format this build does not read. Each is registered,
    // so that loading it says what is wrong with it.
    std::vector<std::string> Unreadable;
};

// Mounts the root over those already mounted: registers what its manifest lists, of
// the kinds the stack knows, and reads no other file. Mounting a root again brings its
// records up to date with the manifest and drops none.
ContentMountResult MountContentRoot(const ContentRootPaths& root, RuntimeAssets& assets);
// The same, for a host that composes no RuntimeAssets.
ContentMountResult MountContentRoot(const ContentRootPaths& root, AssetRegistry& registry,
                                    const AssetKindRegistry& kinds, LoggingProvider& logging);
