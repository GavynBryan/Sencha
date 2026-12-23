#include <assets/cook/CookPrune.h>

#include <assets/cook/CookedCache.h>

#include <set>
#include <string>

std::size_t PruneOrphanedGeneratedArtifacts(
    CookedCacheIndex& index,
    const std::filesystem::path& assetsRoot,
    const std::function<bool(std::string_view sourceRelPath)>& sourceIsLive)
{
    // Listed first: erasing while iterating the map would invalidate iterators.
    std::set<std::string> sources;
    for (const auto& [key, entry] : index.Entries())
        sources.insert(key.Source);

    const auto isLive = [&](const std::string& source) {
        if (sourceIsLive)
            return sourceIsLive(source);
        std::error_code ec;
        return std::filesystem::exists(assetsRoot / source, ec);
    };

    std::size_t pruned = 0;
    for (const std::string& source : sources)
    {
        if (isLive(source))
            continue;

        for (const CookedSourceEntry* entry : index.OfSource(source))
            for (const CookedArtifact& artifact : entry->Artifacts)
            {
                std::error_code ec;
                std::filesystem::remove(assetsRoot / artifact.FileRelPath, ec);
            }
        index.Erase(source);
        ++pruned;
    }

    return pruned;
}
