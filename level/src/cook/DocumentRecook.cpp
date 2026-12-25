#include "DocumentRecook.h"

#include "CookGraph.h"
#include "CookReceipt.h"
#include "DocumentCook.h"
#include "DocumentCookPaths.h"
#include "document/EditorDocument.h"
#include "scene_source/SceneSourcePaths.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>

namespace
{
    CookProfile ProfileLastUsed(const std::filesystem::path& assetsRoot, const CookedEntryKey& cooked,
                                std::span<const CookProfile> profiles, std::string_view defaultProfile)
    {
        DocumentCookReceipt receipt;
        (void)LoadDocumentCookReceipt(DocumentCookReceiptPath(assetsRoot, cooked.Source, cooked.Target), receipt);
        for (const std::string_view id : { std::string_view(receipt.PublishedProfileId), defaultProfile })
            if (const auto named = std::ranges::find(profiles, id, &CookProfile::Id); named != profiles.end())
                return *named;
        return SelectedCookProfile({});
    }

    // An output the profile preserves would keep what the save replaced. It keeps its id, for the
    // next save to find.
    CookProfile WithNothingPreserved(const CookProfile& profile)
    {
        CookProfile remade = profile;
        remade.TargetSteps.clear();
        remade.OutputPolicies.clear();
        for (const CookStepDefinition& step : DocumentCookSteps())
        {
            if (!step.ProfileSelectable)
                continue;
            const bool withdrawn = CookProfileOutputDisposition(profile, step.OutputFamily) == CookOutputDisposition::Withdraw;
            remade.OutputPolicies.push_back({ std::string(step.OutputFamily), withdrawn ? CookOutputDisposition::Withdraw
                                                                                        : CookOutputDisposition::Publish });
            if (!withdrawn)
                remade.TargetSteps.emplace_back(step.Id);
        }
        return remade;
    }

    DocumentCookResult CookFromDisk(const std::filesystem::path& scene,
                                    std::span<const std::filesystem::path> contentRoots,
                                    const std::filesystem::path& assetsRoot, const CookProfile& profile,
                                    LoggingProvider& logging, RuntimeAssets* assets)
    {
        EditorDocument document(logging);
        DocumentCookResult unread;
        if (!LoadDocumentForCook(document, scene, contentRoots, assets, &unread.Error))
            return unread;
        return CookDocument(document, scene.stem().generic_string(), assetsRoot, logging, assets,
                            { .Profile = &profile });
    }
}

std::vector<std::string> RecookComposedDependents(std::span<const std::string> savedAssetPaths,
                                                  std::span<const std::filesystem::path> contentRoots,
                                                  const std::filesystem::path& assetsRoot,
                                                  std::span<const CookProfile> profiles,
                                                  std::string_view defaultProfile,
                                                  LoggingProvider& logging,
                                                  RuntimeAssets* assets)
{
    CookedCacheIndex index;
    const std::filesystem::path indexPath = assetsRoot / kCookedCacheDirName / kCookedCacheIndexFileName;
    if (!CookedCacheIndex::LoadFromFile(indexPath.generic_string(), index))
        return {};

    std::vector<std::string> saved;
    for (const std::string& path : savedAssetPaths)
        saved.emplace_back(ContentRelativePath(path));
    std::vector<CookedEntryKey> dependents;
    const auto cookedByItself = [](const CookedEntryKey& key) {
        return key.Target == DocumentCookTarget(key.Source, std::filesystem::path(key.Source).stem().generic_string());
    };
    for (const auto& [key, entry] : index.Entries())
        if (cookedByItself(key)
            && std::ranges::any_of(entry.AdditionalSources, [&](const CookedAdditionalSource& read) {
                return std::ranges::find(saved, read.RelPath) != saved.end();
            }))
            dependents.push_back(key);

    Logger& log = logging.GetLogger("DocumentRecook");
    std::vector<std::string> recooked;
    for (const CookedEntryKey& key : dependents)
    {
        const std::string& dependent = recooked.emplace_back(key.Source);
        const std::filesystem::path scene = ResolveSceneSourceFile(contentRoots, AssetPathOf(dependent));
        const CookProfile profile = WithNothingPreserved(ProfileLastUsed(assetsRoot, key, profiles, defaultProfile));
        const DocumentCookResult result = CookFromDisk(scene, contentRoots, assetsRoot, profile, logging, assets);
        if (result.Success)
            log.Info("recooked '{}': a scene it composes from was saved", dependent);
        else
            log.Error("recooking '{}' failed: {}", dependent, result.Error);
    }
    return recooked;
}
