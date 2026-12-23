#include "DocumentRecook.h"

#include "DocumentCook.h"
#include "DocumentCookPaths.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>

std::vector<std::string> RecookComposedDependents(std::span<const std::string> savedAssetPaths,
                                                  const std::filesystem::path& assetsRoot,
                                                  double cellSize,
                                                  LoggingProvider& logging,
                                                  RuntimeAssets* assets,
                                                  const LightingCookParams& lighting)
{
    CookedCacheIndex index;
    const std::filesystem::path indexPath = assetsRoot / kCookedCacheDirName / kCookedCacheIndexFileName;
    if (!CookedCacheIndex::LoadFromFile(indexPath.generic_string(), index))
        return {};

    std::vector<std::string> saved;
    for (const std::string& path : savedAssetPaths)
        saved.emplace_back(ContentRelativePath(path));
    std::vector<std::string> dependents;
    const auto cookedByItself = [](const CookedEntryKey& key) {
        return key.Target == DocumentCookTarget(key.Source, std::filesystem::path(key.Source).stem().generic_string());
    };
    for (const auto& [key, entry] : index.Entries())
        if (cookedByItself(key)
            && std::ranges::any_of(entry.AdditionalSources, [&](const CookedAdditionalSource& read) {
                return std::ranges::find(saved, read.RelPath) != saved.end();
            }))
            dependents.push_back(key.Source);

    Logger& log = logging.GetLogger("DocumentRecook");
    for (const std::string& dependent : dependents)
    {
        const DocumentCookResult result =
            CookDocument(assetsRoot / dependent, assetsRoot, cellSize, &logging, assets, lighting);
        if (result.Success)
            log.Info("recooked '{}': a scene it composes from was saved", dependent);
        else
            log.Error("recooking '{}' failed: {}", dependent, result.Error);
    }
    return dependents;
}
