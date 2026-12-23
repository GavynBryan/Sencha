#include <assets/cook/CookPrune.h>

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetRegistry.h>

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

std::vector<CookedSourceEntry> DropGoneSources(CookedCacheIndex& index, const std::filesystem::path& assetsRoot)
{
    std::set<std::string> gone;
    std::vector<CookedSourceEntry> dropped;
    for (const auto& [key, entry] : index.Entries())
        if (std::error_code ec; !std::filesystem::exists(assetsRoot / key.Source, ec) && !ec)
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
