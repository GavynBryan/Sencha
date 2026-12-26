#pragma once

#include "CookReceipt.h"
#include "CookStepCache.h"
#include "CookStepProgress.h"
#include "DocumentCook.h"
#include "DocumentCookFingerprints.h"
#include "DocumentCookPaths.h"
#include "DocumentCookRequest.h"
#include "DocumentCookSnapshot.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetPath.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

// Reuse resolution for one document cook. Both forms read cooked-cache state
// only and run no cook work: the coarsest is a whole-document cache hit that
// republishes nothing; the finer is a per-step reuse of what an earlier cook of
// the source, for any target, made from the same input.

[[nodiscard]] inline bool WithdrawsWhatIsPublished(const DocumentCookRequest& request, const DocumentCookReceipt& published)
{
    return std::ranges::any_of(published.PublishedOutputFamilies, [&request](std::string_view family) {
        return request.Disposition(family) == CookOutputDisposition::Withdraw;
    });
}

// A whole-document cache hit: the resolved identity matches the active
// publication and every published artifact is on disk and unchanged. Returns the
// filled result (and finishes progress) on a hit, or nullopt to cook.
[[nodiscard]] inline std::optional<DocumentCookResult> TryDocumentCookCacheHit(
    const DocumentCookRequest& request, const DocumentCookPaths& paths,
    const std::filesystem::path& assetsRoot, std::string_view sourceRel,
    std::uint64_t documentHash, bool referencedAssetsFresh,
    bool hasCachedReceipt, const DocumentCookReceipt& cachedReceipt,
    CookStepProgress& progress)
{
    if (request.ForceRebuild || !referencedAssetsFresh || !hasCachedReceipt
        || cachedReceipt.PublishedProfileId != request.Profile.Id
        || cachedReceipt.PublishedFingerprint != documentHash
        || WithdrawsWhatIsPublished(request, cachedReceipt))
        return std::nullopt;

    CookedCacheIndex cachedIndex;
    if (!CookedCacheIndex::LoadFromFile(paths.Index.generic_string(), cachedIndex))
        return std::nullopt;

    const CookedSourceEntry* cached = cachedIndex.Find(sourceRel, paths.Target);
    if (cached == nullptr || cached->InputFingerprint != documentHash
        || !CookedSourceArtifactsMatch(assetsRoot, *cached))
        return std::nullopt;

    DocumentCookResult result;
    result.Success = true;
    result.CacheHit = true;
    result.ReusedSteps = request.Graph.OrderedSteps;
    result.ProfileId = request.Profile.Id;
    result.ContentHash = documentHash;
    result.CookedScenePath = paths.Scene;
    if (const CookStepReceipt* publication =
            FindCookStepReceipt(cachedReceipt, DocumentCookStepIds::Publication))
        RestoreDocumentCookResultMetadata(publication->Metadata, result);
    for (const CookedArtifact& artifact : cached->Artifacts)
        if (artifact.Type == AssetType::StaticMesh)
            result.GeneratedMeshPaths.push_back(artifact.Path);
    progress.Finish();
    return result;
}

// The steps kept from earlier cooks that this cook's fingerprints match. A step
// is reusable only if its input is present this cook (no bake lights means no
// direct reuse).
struct DocumentCookReuse
{
    std::optional<CookStepReceipt> Direct;
    std::optional<CookStepReceipt> Ao;
    std::optional<CookStepReceipt> Probes;
    std::optional<CookStepReceipt> Acoustics;
    // Direct is reusable and, if AO is enabled, AO is reusable too: lighting
    // republishes nothing this cook.
    bool ReuseLighting = false;
};

[[nodiscard]] inline DocumentCookReuse ResolveDocumentCookReuse(
    const std::filesystem::path& assetsRoot, std::string_view sourceRel,
    const DocumentCookSnapshot& snapshot, const DocumentCookFingerprints& fingerprints)
{
    const auto kept = [&](bool hasInput, std::string_view step) {
        return hasInput ? FindReusableCookStep(assetsRoot, sourceRel, step,
                                               DocumentCookStepFingerprint(fingerprints, step))
                        : std::nullopt;
    };
    DocumentCookReuse reuse;
    reuse.Direct = kept(BakesLightmap(snapshot), CookStepIds::DirectLightmap);
    reuse.Ao = kept(snapshot.Lighting.Ao.Enabled, CookStepIds::AmbientOcclusion);
    reuse.ReuseLighting = reuse.Direct && (!snapshot.Lighting.Ao.Enabled || reuse.Ao);
    reuse.Probes = kept(!snapshot.ProbeVolumes.empty(), CookStepIds::IrradianceProbes);
    reuse.Acoustics = kept(snapshot.Acoustics.has_value(), CookStepIds::Acoustics);
    return reuse;
}
