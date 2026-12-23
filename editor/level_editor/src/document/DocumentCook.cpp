#include "DocumentCook.h"
#include "DocumentCookInputData.h"

#include "BrushCookInput.h"
#include "CellArtifactCook.h"
#include "CookArtifactTransaction.h"
#include "CookGraph.h"
#include "CookReceipt.h"
#include "CookStepCache.h"
#include "CookStepProgress.h"
#include "CookedSceneAssembly.h"
#include "DocumentAcousticCook.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentBakeOcclusion.h"
#include "DocumentCollisionCook.h"
#include "DocumentCookContext.h"
#include "DocumentCookFingerprints.h"
#include "DocumentCookPaths.h"
#include "DocumentCookReuse.h"
#include "DocumentImportPublisher.h"
#include "DocumentLightmapBake.h"
#include "DocumentNavigationCook.h"
#include "DocumentProbeBake.h"
#include "DocumentPublication.h"
#include "DocumentPublicationPlan.h"
#include "DocumentSerialization.h"
#include "EditorDocument.h"
#include "LinkCook.h"
#include "LightmapSurfaceCook.h"
#include "PublishedCook.h"

#include <math/spatial/TriangleBvh.h>
#include <assets/cook/BrushClustering.h>
#include <assets/cook/CookedCache.h>
#include <assets/cook/DirectLightBake.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/cook/LightmapAtlasPack.h>
#include <assets/cook/TextureCook.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/json/JsonValue.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{
bool CooksInto(const DocumentCookRequest& request, std::string_view step, std::string_view family)
{
    return request.Selects(step) && request.Disposition(family) != CookOutputDisposition::Withdraw;
}

// Which of the steps that read the level's solids run.
struct SolidSteps
{
    bool Collision = false;
    bool Navigation = false;
    bool Acoustics = false;
};

struct SolidArtifacts
{
    std::optional<CookedArtifact> Navigation;
    std::optional<CookedArtifact> Acoustics;
};

// All read the same triangles, so the three agree on what is solid.
bool CookSolidSteps(const DocumentCookContext& ctx, const DocumentCookSnapshot& snapshot, const DocumentCookReuse& reuse,
                    const SolidSteps& runs, std::optional<SmapCollision>& collision, SolidArtifacts& made)
{
    return (!runs.Collision || CookDocumentCollision(ctx, snapshot.Solid, collision))
        && (!runs.Navigation || CookDocumentNavigation(ctx, snapshot, snapshot.Solid, made.Navigation))
        && (!runs.Acoustics || CookDocumentAcoustics(ctx, snapshot, reuse.Acoustics, made.Acoustics));
}

// After the commit, which must not fail over a bake nobody needs.
void TidyKeptSteps(const std::filesystem::path& assetsRoot, std::string_view sourceRel,
                   const DocumentCookFingerprints& fingerprints, const DocumentCookReuse& reuse)
{
    for (const std::optional<CookStepReceipt>* reused : { &reuse.Direct, &reuse.Ao, &reuse.Probes, &reuse.Acoustics })
        if (*reused)
            MarkKeptStepUsed(assetsRoot, sourceRel, (*reused)->StepId,
                             DocumentCookStepFingerprint(fingerprints, (*reused)->StepId));
    DeleteUnusedKeptSteps(CookStateFolder(assetsRoot, sourceRel));
}

// A cook with nothing to do still reports what the brushes and the acoustics it kept are like.
void ReportKept(const DocumentCookSnapshot& snapshot, const std::optional<CookStepReceipt>& acoustics,
                std::string_view stem, DocumentCookResult& result)
{
    result.Diagnostics.insert(result.Diagnostics.begin(), snapshot.BrushDiagnostics.begin(),
                              snapshot.BrushDiagnostics.end());
    if (snapshot.Acoustics && acoustics)
        ReportReusedAcoustics(*acoustics, stem, snapshot.Acoustics->Params, result);
}

DocumentCookResult ExecuteDocumentCook(DocumentCookInput::Data& data,
                                       std::string_view levelName,
                                       std::string_view sourceRel,
                                       const std::filesystem::path& assetsRoot,
                                       LoggingProvider& logging)
{
    DocumentCookResult result;
    const DocumentCookRequest& request = data.Request;
    DocumentCookSnapshot& snapshot = data.Snapshot;
    const CookProfile& profile = request.Profile;
    result.ProfileId = profile.Id;
    result.Diagnostics = snapshot.BrushDiagnostics;
    CookStepProgress progress(request.Control, request.Graph.OrderedSteps);
    if (progress.Cancelled(result))
        return result;
    const bool runReferencedAssets = request.Selects(CookStepIds::ReferencedAssets);
    SolidSteps runs{ .Navigation = CooksInto(request, CookStepIds::Navigation, CookOutputFamilies::Navigation),
                     .Acoustics = CooksInto(request, CookStepIds::Acoustics, CookOutputFamilies::Acoustics) };
    const LightingCookParams& lightmapParams = snapshot.Lighting;
    const double cellSize = request.CellSize;
    std::vector<ProbeVolumeInput>& probeVolumes = snapshot.ProbeVolumes;
    CookChartSet& charts = snapshot.Charts;
    std::vector<LightmapPlacement>& placements = snapshot.Placements;
    CookArtifactTransaction transaction(assetsRoot, sourceRel);
    const DocumentBakeExtent bakeExtent = SelectDocumentBakeExtent(snapshot);

    const DocumentCookFingerprints fingerprints =
        ComputeDocumentCookFingerprints(snapshot, EditorSceneSerializers(), cellSize,
                                        bakeExtent.ReachableHalo, bakeExtent.LinkedHalos);
    const bool bakesLightmap = BakesLightmap(snapshot);
    const std::uint64_t geometryHash = fingerprints.Document;
    const DocumentCookPaths paths = DeriveDocumentCookPaths(
        assetsRoot, sourceRel, levelName, request.OutputNamespace, geometryHash);

    // Referenced-asset freshness runs before the whole-document fast path: a
    // changed or missing referenced import produces a non-empty prepared set,
    // which defeats the cache hit so the import re-publishes this cook. The
    // prepared bytes publish through the transaction below (or are discarded on
    // a hit). The scan is cheap when every source is fresh (stat checks).
    PendingAssetImport pendingImports;
    if (runReferencedAssets)
    {
        progress.Begin(CookStepIds::ReferencedAssets);
        PngTextureImporter textureImporter;
        AssetImporterRegistry importers;
        importers.Register(textureImporter);
        (void)PrepareAssetsOnDemand(assetsRoot, importers, logging, pendingImports);
        progress.Complete();
    }
    const bool referencedAssetsFresh = pendingImports.Artifacts.empty();

    const DocumentCookReuse reuse = request.ForceRebuild
        ? DocumentCookReuse{}
        : ResolveDocumentCookReuse(assetsRoot, sourceRel, snapshot, fingerprints);
    DocumentCookReceipt cachedReceipt;
    const bool hasCachedReceipt = !request.ForceRebuild
        && LoadDocumentCookReceipt(paths.Receipt, cachedReceipt);
    if (std::optional<DocumentCookResult> hit = TryDocumentCookCacheHit(
            request, paths, assetsRoot, sourceRel, geometryHash,
            referencedAssetsFresh, hasCachedReceipt, cachedReceipt, progress))
    {
        ReportKept(snapshot, reuse.Acoustics, paths.Stem, *hit);
        return *hit;
    }

    progress.Begin(DocumentCookStepIds::BrushCells);
    std::vector<BrushCell> cells = ClusterBrushesIntoCells(snapshot.Brushes.Render, cellSize);
    progress.Complete();
    if (progress.Cancelled(result))
        return result;
    CookedCacheIndex priorIndex;
    (void)CookedCacheIndex::LoadFromFile(paths.Index.generic_string(), priorIndex);
    const CookedSourceEntry* published = priorIndex.Find(sourceRel, paths.Target);
    SmapSidecars sidecars;
    runs.Collision = NeedsCollisionBake(request, assetsRoot, published, sidecars.Collision);

    // Pack the atlas and write final atlas UVs into the cell vertices BEFORE
    // the per-cell mesh bake: the weld compares whole vertices, so identical
    // UVs weld chart interiors and differing UVs split chart borders, with no
    // dedicated chart-splitting logic.
    LightmapAtlasLayout atlasLayout;
    if (bakesLightmap)
    {
        progress.Begin(DocumentCookStepIds::LightmapSurfaces);
        std::string surfaceError;
        if (!LayoutLightmapSurfaces(cells, placements, charts, lightmapParams,
                                    snapshot.PassthroughScene, logging, atlasLayout,
                                    &surfaceError))
        {
            result.Error = "CookDocument: " + surfaceError;
            return result;
        }
        progress.Complete();
        if (progress.Cancelled(result))
            return result;
    }

    JsonValue::Array cellEntities;
    DocumentArtifactCatalog catalog;
    std::optional<CookedArtifact> directLightmapArtifact;
    std::optional<CookedArtifact> ambientOcclusionArtifact;
    std::optional<CookedArtifact> probeArtifact;
    SolidArtifacts ofSolids;
    std::vector<PendingCellMesh> pendingMeshes;

    const DocumentCookContext ctx{
        .AssetsRoot = assetsRoot,
        .Paths = paths,
        .Transaction = transaction,
        .Catalog = catalog,
        .Progress = progress,
        .Logging = logging,
        .Result = result,
    };

    if (!EmitCellArtifacts(ctx, cells, pendingMeshes, cellEntities))
        return result;

    if (!CookSolidSteps(ctx, snapshot, reuse, runs, sidecars.Collision, ofSolids))
        return result;

    // One occlusion BVH over every cell's world triangles serves both bakes:
    // a light in one cell shadows onto its neighbors, and probe rays see the
    // whole document plus any neighbor-zone halo within reach.
    TriangleBvh occlusionBvh;
    std::vector<LinkedBakeDomain> linkedDomains;
    result.LinkedHaloCount = bakeExtent.LinkedHalos.size();
    const bool needsOcclusion = (bakesLightmap && !reuse.ReuseLighting)
        || (!probeVolumes.empty() && !reuse.Probes);
    if (needsOcclusion)
    {
        progress.Begin(DocumentCookStepIds::OcclusionGeometry);
        occlusionBvh = BuildDocumentOcclusionBvh(pendingMeshes, snapshot, bakeExtent);
        linkedDomains = BuildLinkedBakeDomains(bakeExtent.LinkedHalos);
        progress.Complete();
        if (progress.Cancelled(result))
            return result;
    }

    // Resolve the publication plan: what this cook produces, and what a Preserve
    // disposition carries forward from the active published entry so a preserved
    // output stays referenced instead of orphaned on disk.
    DocumentPublicationPlan plan = ResolveDocumentPublicationPlan(
        request, /*directProduced*/ bakesLightmap,
        /*aoProduced*/ bakesLightmap && lightmapParams.Ao.Enabled,
        /*probesProduced*/ !probeVolumes.empty(),
        OutcomeOf(runs.Collision, sidecars.Collision.has_value()),
        OutcomeOf(runs.Navigation, ofSolids.Navigation.has_value()),
        OutcomeOf(runs.Acoustics, ofSolids.Acoustics.has_value()), published);
    std::string preserveError;
    if (!plan.ValidatePreservedLighting(assetsRoot, &preserveError))
    {
        result.Error = "CookDocument: " + preserveError;
        return result;
    }
    plan.WithdrawUnreadable(assetsRoot, result.Diagnostics);

    // Bake static direct lighting into the zone's lightmap atlas. The lights
    // were collected up front (folded into the cook hash).
    if (bakesLightmap)
    {
        if (!BakeDocumentLightmap(ctx, snapshot, cells, atlasLayout, occlusionBvh,
                                  linkedDomains, reuse, cellEntities,
                                  directLightmapArtifact, ambientOcclusionArtifact))
            return result;
    }

    // Bake authored irradiance-probe volumes into the zone's .sprobe. Bounce
    // comes from Direct and Indirect lights against the same occlusion BVH.
    if (!probeVolumes.empty())
    {
        if (!BakeDocumentProbes(ctx, snapshot, occlusionBvh, linkedDomains, reuse,
                                probeArtifact))
            return result;
    }

    // Families the profile keeps but this cook does not rebake: re-emit their
    // references and carry the prior published artifacts forward.
    ApplyPreservedPublication(plan, catalog, cellEntities);
    sidecars.Probes = catalog.SidecarRef(AssetType::ProbeVolume);
    sidecars.Navigation = catalog.SidecarRef(AssetType::Navigation);
    sidecars.Acoustics = catalog.SidecarRef(AssetType::Acoustics);

    if (!WriteCookedSceneArtifacts(ctx, snapshot, pendingMeshes, cellEntities, sidecars))
        return result;

    if (!StageDocumentIndex(ctx, sourceRel, geometryHash, runReferencedAssets,
                            std::move(pendingImports), snapshot.ComposedFrom))
        return result;

    result.CellCount = cells.size();
    if (!StageDocumentReceipt(ctx, sourceRel, geometryHash, profile, fingerprints,
                              reuse, plan, directLightmapArtifact,
                              ambientOcclusionArtifact, probeArtifact, ofSolids.Acoustics))
        return result;

    progress.Begin(DocumentCookStepIds::Publication);
    if (progress.Cancelled(result))
        return result;
    std::string cookError;
    if (!transaction.Commit(&cookError))
    {
        result.Error = "CookDocument: " + cookError;
        return result;
    }
    progress.Complete();
    TidyKeptSteps(assetsRoot, sourceRel, fingerprints, reuse);

    result.Success = true;
    result.CookedScenePath = paths.Scene;
    result.ContentHash = geometryHash;
    result.CellCount = cells.size();
    progress.Finish();
    return result;
}

void LogCookDiagnostics(Logger& log, std::string_view levelName, std::span<const CookDiagnostic> diagnostics)
{
    for (const CookDiagnostic& diagnostic : diagnostics)
        switch (diagnostic.Severity)
        {
        case CookDiagnosticSeverity::Info:
            log.Info("cook '{}': {}", levelName, diagnostic.Message);
            break;
        case CookDiagnosticSeverity::Warning:
            log.Warn("cook '{}': {}", levelName, diagnostic.Message);
            break;
        case CookDiagnosticSeverity::Error:
            log.Error("cook '{}': {}", levelName, diagnostic.Message);
            break;
        }
}
} // namespace

DocumentCookResult ExecuteDocumentCook(DocumentCookInput input,
                                       std::string_view levelName,
                                       std::string_view sourceRel,
                                       const std::filesystem::path& assetsRoot,
                                       LoggingProvider& logging)
{
    if (input.Input == nullptr)
    {
        DocumentCookResult result;
        result.Error = "CookDocument: empty cook input";
        return result;
    }
    DocumentCookResult result = ExecuteDocumentCook(*input.Input, levelName, sourceRel, assetsRoot, logging);
    LogCookDiagnostics(logging.GetLogger<EditorDocument>(), levelName, result.Diagnostics);
    return result;
}

namespace
{
    DocumentCookResult MountPublishedScene(DocumentCookResult result, const std::filesystem::path& assetsRoot,
                                           RuntimeAssets* assets)
    {
        if (result.Success && assets != nullptr)
            MountStandaloneCook(ResolveContentRoot(assetsRoot), *assets, result.CookedScenePath);
        return result;
    }
}

DocumentCookResult CookDocument(const std::filesystem::path& authoredLevelPath,
                          const std::filesystem::path& assetsRoot,
                          double cellSize,
                          LoggingProvider* logging,
                          RuntimeAssets* assets,
                          const LightingCookParams& lightmapParams,
                          const DocumentCookOptions& options)
{
    // A sink-less local logger keeps the no-logging call headless and silent.
    LoggingProvider silent;
    LoggingProvider& log = logging != nullptr ? *logging : silent;
    EditorDocument doc(log);
    if (std::string loadError; !LoadDocumentForCook(doc, authoredLevelPath, assetsRoot, assets, &loadError))
    {
        DocumentCookResult result;
        result.Error = "CookDocument: could not load '" + authoredLevelPath.generic_string() + "': " + loadError;
        return result;
    }

    std::error_code ec;
    const std::string sourceRel =
        std::filesystem::relative(authoredLevelPath, assetsRoot, ec).generic_string();
    std::string inputError;
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        doc, assetsRoot, cellSize, log, assets, lightmapParams, options, &inputError);
    if (!input.has_value())
    {
        DocumentCookResult result;
        result.Error = "CookDocument: " + inputError;
        return result;
    }
    return MountPublishedScene(ExecuteDocumentCook(std::move(*input), authoredLevelPath.stem().generic_string(),
                                                   sourceRel, assetsRoot, log),
                               assetsRoot, assets);
}

DocumentCookResult CookDocument(const EditorDocument& liveDocument,
                          std::string_view levelName,
                          const std::filesystem::path& assetsRoot,
                          double cellSize,
                          LoggingProvider& logging,
                          RuntimeAssets* assets,
                          const LightingCookParams& lightmapParams,
                          const DocumentCookOptions& options)
{
    std::string inputError;
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        liveDocument, assetsRoot, cellSize, logging, assets, lightmapParams, options, &inputError);
    if (!input.has_value())
    {
        DocumentCookResult result;
        result.Error = "CookDocument: " + inputError;
        return result;
    }

    const std::string sourceRel = StandaloneCookSource(liveDocument, levelName);
    return MountPublishedScene(ExecuteDocumentCook(std::move(*input), levelName, sourceRel, assetsRoot, logging),
                               assetsRoot, assets);
}
