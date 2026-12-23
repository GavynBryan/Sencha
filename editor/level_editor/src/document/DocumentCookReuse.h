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
// republishes nothing; the finer is a per-step reuse of a prior
// receipt's still-valid artifact.

// A level cooked on its own and as a world's zone shares one receipt and one
// index entry, but each publishes in its own folder: the entry is this cook's
// only when what it records lies under this cook's stem.
[[nodiscard]] inline bool PublishedUnder(std::string_view stem, const CookedSourceEntry& entry)
{
    return std::ranges::all_of(entry.Artifacts, [stem](const CookedArtifact& artifact) {
        const std::string_view path = ContentRelativePath(artifact.Path);
        return path.starts_with(stem) && path.substr(stem.size()).starts_with('/');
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
        || cachedReceipt.PublishedFingerprint != documentHash)
        return std::nullopt;

    CookedCacheIndex cachedIndex;
    std::error_code ec;
    if (!CookedCacheIndex::LoadFromFile(paths.Index.generic_string(), cachedIndex)
        || !std::filesystem::exists(paths.Scene, ec))
        return std::nullopt;

    const CookedSourceEntry* cached = cachedIndex.Find(sourceRel);
    if (cached == nullptr || cached->InputFingerprint != documentHash
        || !PublishedUnder(paths.Stem, *cached)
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

// The prior receipt's reusable steps, resolved against this cook's
// fingerprints. A step is reusable only if its input is present this cook (no
// bake lights means no direct reuse) and its fingerprint still matches.
struct DocumentCookReuse
{
    const CookStepReceipt* Direct = nullptr;
    const CookStepReceipt* Ao = nullptr;
    const CookStepReceipt* Probes = nullptr;
    const CookStepReceipt* Acoustics = nullptr;
    // Direct is reusable and, if AO is enabled, AO is reusable too: lighting
    // republishes nothing this cook.
    bool ReuseLighting = false;
};

[[nodiscard]] inline DocumentCookReuse ResolveDocumentCookReuse(
    const DocumentCookReceipt* priorReceipt, const std::filesystem::path& assetsRoot,
    const DocumentCookSnapshot& snapshot, const DocumentCookFingerprints& fingerprints)
{
    DocumentCookReuse reuse;
    reuse.Direct = BakesLightmap(snapshot)
        ? FindReusableCookStep(priorReceipt, assetsRoot, CookStepIds::DirectLightmap,
                               fingerprints.Direct)
        : nullptr;
    reuse.Ao = snapshot.Lighting.Ao.Enabled
        ? FindReusableCookStep(priorReceipt, assetsRoot, CookStepIds::AmbientOcclusion,
                               fingerprints.Ao)
        : nullptr;
    reuse.ReuseLighting = reuse.Direct != nullptr
        && (!snapshot.Lighting.Ao.Enabled || reuse.Ao != nullptr);
    reuse.Probes = !snapshot.ProbeVolumes.empty()
        ? FindReusableCookStep(priorReceipt, assetsRoot, CookStepIds::IrradianceProbes,
                               fingerprints.Probe)
        : nullptr;
    reuse.Acoustics = snapshot.Acoustics.has_value()
        ? FindReusableCookStep(priorReceipt, assetsRoot, CookStepIds::Acoustics,
                               fingerprints.Acoustics)
        : nullptr;
    return reuse;
}
