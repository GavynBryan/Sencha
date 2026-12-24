#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

class AssetRegistry;
class LoggingProvider;

// Lists a project's roots again whenever the asset registry has changed, so that a
// game finds what Kyusu saved, made or renamed since the last cook.
// A listing reads every authored file of the root; with no change it costs a comparison.
class ContentRootListing
{
public:
    // Made after the roots are mounted, which leaves them listed.
    ContentRootListing(const AssetRegistry& registry, std::vector<std::filesystem::path> roots, LoggingProvider& logging);

    void Update();

private:
    const AssetRegistry& Registry;
    std::vector<std::filesystem::path> Roots;
    LoggingProvider& Logging;
    std::uint64_t ListedRevision;
};
