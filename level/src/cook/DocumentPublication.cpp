#include "DocumentPublication.h"

#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "DocumentCookContext.h"
#include "CookGraph.h"
#include "CookStepCache.h"
#include "DocumentAcousticCook.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookReuse.h"
#include "DocumentImportPublisher.h"

#include <assets/cook/CookPrune.h>
#include <core/assets/AssetPath.h>

#include <core/hash/ContentHash.h>

#include <cstdint>
#include <string>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
    // A step's receipt dependency edges, sourced from the cook graph so the
    // topology has one home. Each graph edge is paired with the input
    // fingerprint that gates its reuse.
    std::vector<std::pair<std::string, std::uint64_t>> StepDependencies(
        std::string_view stepId, const DocumentCookFingerprints& fingerprints)
    {
        std::vector<std::pair<std::string, std::uint64_t>> dependencies;
        const CookStepDefinition* step = FindDocumentCookStep(stepId);
        if (step != nullptr)
            for (std::string_view dependency : step->Dependencies)
                dependencies.emplace_back(
                    std::string(dependency),
                    DocumentCookStepFingerprint(fingerprints, dependency));
        return dependencies;
    }

    // A scene moved outside Kyusu took its id along, and only one file may go by it. What a world
    // published goes by ids of its own, and the world still loads it.
    std::vector<CookedSourceEntry> ForgetWhereASourceWas(CookedCacheIndex& index, const CookedSourceEntry& cooked,
                                                         std::span<const std::filesystem::path> contentRoots)
    {
        std::vector<CookedSourceEntry> forgotten;
        if (!cooked.SourceId.IsValid())
            return forgotten;
        for (const auto& [key, entry] : index.Entries())
            if (key.Source != cooked.SourceRelPath && entry.SourceId == cooked.SourceId
                && !IsInWorldGeneration(key.Target) && IsSourceGone(contentRoots, key.Source))
                forgotten.push_back(entry);
        for (const CookedSourceEntry& entry : forgotten)
            index.Erase({ entry.SourceRelPath, entry.Target });
        return forgotten;
    }

    void Withdraw(const DocumentCookContext& ctx, const std::string& fileRelPath, std::string assetPath)
    {
        ctx.Transaction.Withdraw(ctx.AssetsRoot / fileRelPath);
        ctx.Result.WithdrawnPaths.push_back(std::move(assetPath));
    }

    // Puts the cook's entry in place of the last one, and withdraws what only the last one named.
    void Supersede(const DocumentCookContext& ctx, CookedCacheIndex& index, CookedSourceEntry entry,
                   std::span<const std::filesystem::path> contentRoots)
    {
        std::vector<CookedSourceEntry> superseded = ForgetWhereASourceWas(index, entry, contentRoots);
        if (const CookedSourceEntry* last = index.Find(entry.SourceRelPath, entry.Target))
            superseded.push_back(*last);
        index.Put(std::move(entry));
        for (CookedArtifact& artifact : UnneededArtifacts(superseded, index))
            Withdraw(ctx, artifact.FileRelPath, std::move(artifact.Path));
    }
}

bool StageCookedIndex(const CookedCacheIndex& index, const std::filesystem::path& file, CookArtifactTransaction& transaction)
{
    return transaction.Seed(file) && index.SaveToFile(transaction.Stage(file).generic_string());
}

bool StageDocumentIndex(const DocumentCookContext& ctx, std::string_view sourceRel,
                        std::uint64_t documentHash, bool runReferencedAssets,
                        PendingAssetImport pendingImports, const DocumentCookSnapshot& snapshot)
{
    DocumentArtifactCatalog& catalog = ctx.Catalog;
    const DocumentCookPaths& paths = ctx.Paths;
    const std::filesystem::path& assetsRoot = ctx.AssetsRoot;
    CookArtifactTransaction& transaction = ctx.Transaction;
    DocumentCookResult& result = ctx.Result;

    // The index loads active (prepare left it untouched); the prepared imports,
    // their index deltas, and the level entry then publish through this one staged
    // index and the transaction, committing together.
    CookedCacheIndex index;
    (void)CookedCacheIndex::LoadFromFile(paths.Index.generic_string(), index); // cold cache is fine

    std::string cookError;
    if (runReferencedAssets)
    {
        std::unordered_set<std::string> documentArtifactPaths;
        for (const CookedArtifact& artifact : catalog.Artifacts())
            documentArtifactPaths.insert(artifact.FileRelPath);
        for (const PreparedCookedArtifact& prepared : pendingImports.Artifacts)
            if (documentArtifactPaths.count(prepared.Artifact.FileRelPath) != 0)
            {
                result.Error = "CookDocument: referenced import collides with "
                    "generated artifact '" + prepared.Artifact.FileRelPath + "'";
                return false;
            }
        DocumentImportPublisher publisher(transaction, assetsRoot, index);
        if (!PublishAssetImport(std::move(pendingImports), publisher, &cookError))
        {
            result.Error = "CookDocument: " + cookError;
            return false;
        }
    }
    CookedSourceEntry entry;
    entry.SourceRelPath = std::string(sourceRel);
    entry.Target = paths.Target;
    entry.SourceId = snapshot.SourceId;
    entry.InputFingerprint = documentHash;
    for (const std::string& source : snapshot.ComposedFrom)
        entry.AdditionalSources.push_back({ .RelPath = std::string(ContentRelativePath(source)) });
    for (CookedArtifact& artifact : catalog.Artifacts())
    {
        // Preserved artifacts already exist in the active tree, so hash them in
        // place; produced ones are staged and hashed from staging.
        const std::filesystem::path active = assetsRoot / artifact.FileRelPath;
        const std::filesystem::path contentPath =
            catalog.IsPreserved(artifact.FileRelPath) ? active : transaction.Stage(active);
        std::uint64_t hash = 0;
        if (HashFileContents(contentPath.generic_string(), hash))
            artifact.ContentHash = hash;
    }
    entry.Artifacts = catalog.Artifacts();
    Supersede(ctx, index, std::move(entry), snapshot.ContentRoots);
    if (!StageCookedIndex(index, paths.Index, transaction))
    {
        result.Error = "CookDocument: could not stage cooked cache index";
        return false;
    }
    return true;
}

namespace
{
struct BakedStep
{
    std::string_view Step;
    const std::optional<CookedArtifact>& Artifact;
    bool Reused = false;
};

// Copies what a step baked to where a later cook finds it by its fingerprint.
bool KeepForReuse(const DocumentCookContext& ctx, std::string_view sourceRel, const DocumentCookFingerprints& fingerprints,
                  const BakedStep& bake)
{
    const std::uint64_t fingerprint = DocumentCookStepFingerprint(fingerprints, bake.Step);
    std::string error;
    CookStepReceipt step{
        .StepId = std::string(bake.Step),
        .Version = FindDocumentCookStep(bake.Step)->Version,
        .InputFingerprint = fingerprint,
        .Dependencies = StepDependencies(bake.Step, fingerprints),
        .Artifacts = { *bake.Artifact },
        .Metadata = bake.Step == CookStepIds::Acoustics ? AcousticReceiptMetadata(ctx.Result) : JsonValue{},
    };
    if (KeepCookStep(std::move(step), ctx.AssetsRoot, sourceRel, ctx.Transaction, &error))
        return true;
    ctx.Result.Error = "CookDocument: " + error;
    return false;
}

bool StageCookState(const DocumentCookContext& ctx, std::string_view sourceRel, const DocumentCookReceipt& receipt)
{
    std::string error;
    if (!SaveDocumentCookReceipt(ctx.Transaction.Stage(ctx.Paths.Receipt), receipt, &error))
        ctx.Result.Error = "CookDocument: " + error;
    else if (!NameCookState(ctx.AssetsRoot, sourceRel, ctx.Transaction))
        ctx.Result.Error =
            "CookDocument: could not write in '" + CookStateFolder(ctx.AssetsRoot, sourceRel).generic_string() + "'";
    return ctx.Result.Error.empty();
}
} // namespace

bool StageDocumentReceipt(const DocumentCookContext& ctx, std::string_view sourceRel,
                          std::uint64_t documentHash, const CookProfile& profile,
                          const DocumentCookFingerprints& fingerprints,
                          const DocumentCookReuse& reuse,
                          const DocumentPublicationPlan& plan,
                          const std::optional<CookedArtifact>& directArtifact,
                          const std::optional<CookedArtifact>& aoArtifact,
                          const std::optional<CookedArtifact>& probeArtifact,
                          const std::optional<CookedArtifact>& acousticArtifact)
{
    DocumentArtifactCatalog& catalog = ctx.Catalog;
    const DocumentCookPaths& paths = ctx.Paths;
    DocumentCookResult& result = ctx.Result;
    const std::string stemStr(ctx.Stem());
    DocumentCookReceipt receipt;
    receipt.Target = paths.Target;
    receipt.PublishedProfileId = profile.Id;
    receipt.PublishedFingerprint = documentHash;
    // A family is published if this cook produced it or preserved a prior output.
    const auto published = [](FamilyPublication state)
    {
        return state == FamilyPublication::Produced
            || state == FamilyPublication::Preserved;
    };
    receipt.PublishedOutputFamilies = {
        std::string(CookOutputFamilies::Structure),
    };
    if (published(plan.Collision))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::Collision));
    if (CookProfileOutputDisposition(profile, CookOutputFamilies::ReferencedAssets)
        != CookOutputDisposition::Withdraw)
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::ReferencedAssets));
    if (published(plan.DirectLightmap))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::DirectLightmap));
    if (published(plan.AmbientOcclusion))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::AmbientOcclusion));
    if (published(plan.IrradianceProbes))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::IrradianceProbes));
    if (published(plan.Navigation))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::Navigation));
    if (published(plan.Acoustics))
        receipt.PublishedOutputFamilies.push_back(
            std::string(CookOutputFamilies::Acoustics));

    const std::pair<bool, std::string> withdrawals[] = {
        { plan.WithdrawDirect, LightmapAtlasRel(stemStr) },
        { plan.WithdrawAo, AoAtlasRel(stemStr) },
        { plan.WithdrawProbe, ProbeVolumeRel(stemStr) },
        { plan.WithdrawNavigation, NavigationRel(stemStr) },
        { plan.WithdrawAcoustics, AcousticsRel(stemStr) },
        { plan.WithdrawCollision, CollisionRel(stemStr) },
    };
    for (const auto& [withdrawn, file] : withdrawals)
        if (withdrawn)
            Withdraw(ctx, CookedFilePath(file), AssetPathOf(file));

    PutCookStepReceipt(receipt, CookStepReceipt{
        .StepId = std::string(DocumentCookStepIds::BrushCells),
        .Version = FindDocumentCookStep(DocumentCookStepIds::BrushCells)->Version,
        .InputFingerprint = fingerprints.Brush,
    });
    PutCookStepReceipt(receipt, CookStepReceipt{
        .StepId = std::string(DocumentCookStepIds::LightmapSurfaces),
        .Version = FindDocumentCookStep(DocumentCookStepIds::LightmapSurfaces)->Version,
        .InputFingerprint = fingerprints.LightmapSurfaces,
        .Dependencies = StepDependencies(
            DocumentCookStepIds::LightmapSurfaces, fingerprints),
    });
    PutCookStepReceipt(receipt, CookStepReceipt{
        .StepId = std::string(DocumentCookStepIds::OcclusionGeometry),
        .Version = FindDocumentCookStep(DocumentCookStepIds::OcclusionGeometry)->Version,
        .InputFingerprint = fingerprints.Occlusion,
        .Dependencies = StepDependencies(
            DocumentCookStepIds::OcclusionGeometry, fingerprints),
    });

    const BakedStep bakes[] = {
        { CookStepIds::DirectLightmap, directArtifact, reuse.ReuseLighting },
        { CookStepIds::AmbientOcclusion, aoArtifact, reuse.ReuseLighting },
        { CookStepIds::IrradianceProbes, probeArtifact, reuse.Probes.has_value() },
        { CookStepIds::Acoustics, acousticArtifact, reuse.Acoustics.has_value() },
    };
    for (const BakedStep& bake : bakes)
        if (bake.Artifact.has_value() && !bake.Reused && !KeepForReuse(ctx, sourceRel, fingerprints, bake))
            return false;
    PutCookStepReceipt(receipt, CookStepReceipt{
        .StepId = std::string(DocumentCookStepIds::Publication),
        .Version = FindDocumentCookStep(DocumentCookStepIds::Publication)->Version,
        .InputFingerprint = documentHash,
        .Artifacts = std::move(catalog.Artifacts()),
        .Metadata = DocumentCookResultMetadata(result),
    });
    return StageCookState(ctx, sourceRel, receipt);
}
