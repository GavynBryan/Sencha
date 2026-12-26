#include <assets/cook/CookPrune.h>

#include <assets/cook/CookedCache.h>
#include <core/assets/ContentFolder.h>

#include <algorithm>
#include <set>
#include <system_error>

namespace
{
// An index can be edited by hand; nothing it says makes this delete authored content.
bool IsInCookedFolder(const std::filesystem::path& file)
{
    const std::filesystem::path normal = file.lexically_normal();
    return normal.is_relative() && *normal.begin() == kCookedCacheDirName;
}
} // namespace

bool IsSourceGone(std::span<const std::filesystem::path> contentRoots, std::string_view sourceRel)
{
    return !contentRoots.empty() && std::ranges::all_of(contentRoots, [&](const std::filesystem::path& root) {
        std::error_code ec;
        return std::filesystem::is_directory(root, ec) && !std::filesystem::exists(root / sourceRel, ec) && !ec;
    });
}

bool MayHoldSourcesOf(const CookedCacheIndex& index, std::span<const std::filesystem::path> contentRoots)
{
    return std::ranges::any_of(index.Entries(),
                               [&](const auto& cooked) { return !IsSourceGone(contentRoots, cooked.first.Source); });
}

std::vector<CookedSourceEntry> DropGoneSources(CookedCacheIndex& index,
                                               std::span<const std::filesystem::path> contentRoots)
{
    std::set<std::string> gone;
    std::vector<CookedSourceEntry> dropped;
    for (const auto& [key, entry] : index.Entries())
        if (IsSourceGone(contentRoots, key.Source))
        {
            gone.insert(key.Source);
            dropped.push_back(entry);
        }
    for (const std::string& source : gone)
        index.Erase(source);
    return dropped;
}

std::vector<CookedArtifact> UnneededArtifacts(std::span<const CookedSourceEntry> dropped,
                                              const CookedCacheIndex& index)
{
    std::set<std::string_view> named;
    for (const auto& [key, entry] : index.Entries())
        for (const CookedArtifact& artifact : entry.Artifacts)
            named.insert(artifact.FileRelPath);
    std::vector<CookedArtifact> unneeded;
    for (const CookedSourceEntry& entry : dropped)
        for (const CookedArtifact& artifact : entry.Artifacts)
            if (IsInCookedFolder(artifact.FileRelPath) && !named.contains(artifact.FileRelPath)
                && !IsInWorldGeneration(artifact.FileRelPath))
                unneeded.push_back(artifact);
    return unneeded;
}

std::size_t DeleteDroppedArtifacts(std::span<const CookedSourceEntry> dropped, const CookedCacheIndex& index,
                                   const std::filesystem::path& assetsRoot)
{
    std::size_t deleted = 0;
    std::error_code ec;
    for (const CookedArtifact& artifact : UnneededArtifacts(dropped, index))
        if (std::filesystem::remove(assetsRoot / artifact.FileRelPath, ec))
            ++deleted;
    return deleted;
}
