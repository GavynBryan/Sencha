#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

class AssetRegistry;
class LoggingProvider;

// Keeps the content manifests of a project's roots at what the registry holds, so
// that a game finds what Kyusu saved, made or renamed since the last cook.
// Costs one listing of each root after a change to the registry, else a comparison.
class ContentRootListing
{
public:
    // The registry has just mounted the roots.
    ContentRootListing(const AssetRegistry& registry, std::vector<std::filesystem::path> roots, LoggingProvider& logging);

    void Update();

private:
    const AssetRegistry& Registry;
    std::vector<std::filesystem::path> Roots;
    LoggingProvider& Logging;
    std::uint64_t ListedRevision;
};
