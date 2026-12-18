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
#include "DocumentArtifactCatalog.h"
#include "DocumentBakeOcclusion.h"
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

#include <core/assets/AssetPath.h>
#include <assets/cook/BakeBvh.h>
#include <assets/cook/BrushClustering.h>
#include <assets/cook/CookedCache.h>
#include <assets/cook/DirectLightBake.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/cook/LightmapAtlasPack.h>
#include <assets/cook/TextureCook.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/json/JsonValue.h>
#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

DocumentCookResult ExecuteDocumentCook(DocumentCookInput input,
                                       std::string_view levelName,
                                       std::string_view sourceRel,
                                       const std::filesystem::path& assetsRoot,
                                       LoggingProvider& logging)
{
    DocumentCookResult result;
    if (input.Input == nullptr)
    {
        result.Error = "CookDocument: empty cook input";
        return result;
    }
    DocumentCookInput::Data& data = *input.Input;
    const DocumentCookRequest& request = data.Request;
    DocumentCookSnapshot& snapshot = data.Snapshot;
    const CookProfile& profile = request.Profile;
    result.ProfileId = profile.Id;
    result.Diagnostics = snapshot.BrushDiagnostics;
    CookStepProgress progress(request.Control, request.Graph.OrderedSteps);
    if (progress.Cancelled(result))
        return result;
    const bool runCollisionTarget = request.Selects(CookStepIds::Collision);
    const bool runReferencedAssets = request.Selects(CookStepIds::ReferencedAssets);
    const bool runNavigation = request.Selects(CookStepIds::Navigation)
        && request.Disposition(CookOutputFamilies::Navigation) != CookOutputDisposition::Withdraw;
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

    DocumentCookReceipt cachedReceipt;
    const bool hasCachedReceipt = !request.ForceRebuild
        && LoadDocumentCookReceipt(paths.Receipt, cachedReceipt);
    std::error_code cacheEc;
    if (std::optional<DocumentCookResult> hit = TryDocumentCookCacheHit(
            request, paths, assetsRoot, sourceRel, geometryHash,
            referencedAssetsFresh, hasCachedReceipt, cachedReceipt, progress))
    {
        hit->Diagnostics.insert(hit->Diagnostics.begin(), snapshot.BrushDiagnostics.begin(),
                                snapshot.BrushDiagnostics.end());
        return *hit;
    }

    const DocumentCookReceipt* priorReceipt = hasCachedReceipt ? &cachedReceipt : nullptr;
    const DocumentCookReuse reuse =
        ResolveDocumentCookReuse(priorReceipt, assetsRoot, snapshot, fingerprints);
    progress.Begin(DocumentCookStepIds::BrushCells);
    std::vector<BrushCell> cells = ClusterBrushesIntoCells(snapshot.Brushes.Render, cellSize);
    // Collision and navigation read the render cells unless some brush asked
    // to collide otherwise than it is drawn.
    std::vector<BrushCell> ownCollisionCells;
    if (snapshot.Brushes.Collision.has_value())
        ownCollisionCells = ClusterBrushesIntoCells(*snapshot.Brushes.Collision, cellSize);
    const std::vector<BrushCell>& collisionCells =
        snapshot.Brushes.Collision.has_value() ? ownCollisionCells : cells;
    progress.Complete();
    if (progress.Cancelled(result))
        return result;
    // No prior published .smap means no prior collision cells to carry
    // forward, so collision must be produced even if the profile skips it.
    const bool runCollision = runCollisionTarget
        || !std::filesystem::exists(paths.Scene, cacheEc);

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
    std::vector<CellCollisionEntry> collisionEntries;
    std::optional<CookedArtifact> directLightmapArtifact;
    std::optional<CookedArtifact> ambientOcclusionArtifact;
    std::optional<CookedArtifact> probeArtifact;
    std::optional<CookedArtifact> navigationArtifact;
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

    if (!EmitCellArtifacts(ctx, cells, collisionCells, runCollision, pendingMeshes, cellEntities,
                           collisionEntries))
        return result;

    // Navigation reads the same cells the collision bake just consumed, so the
    // two products agree on what is solid.
    if (runNavigation
        && !CookDocumentNavigation(ctx, snapshot, collisionCells, navigationArtifact))
        return result;

    // One occlusion BVH over every cell's world triangles serves both bakes:
    // a light in one cell shadows onto its neighbors, and probe rays see the
    // whole document plus any neighbor-zone halo within reach.
    BakeBvh occlusionBvh;
    std::vector<LinkedBakeDomain> linkedDomains;
    result.LinkedHaloCount = bakeExtent.LinkedHalos.size();
    const bool needsOcclusion = (bakesLightmap && !reuse.ReuseLighting)
        || (!probeVolumes.empty() && reuse.Probes == nullptr);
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
    CookedCacheIndex priorIndex;
    (void)CookedCacheIndex::LoadFromFile(paths.Index.generic_string(), priorIndex);
    DocumentPublicationPlan plan = ResolveDocumentPublicationPlan(
        request, /*directProduced*/ bakesLightmap,
        /*aoProduced*/ bakesLightmap && lightmapParams.Ao.Enabled,
        /*probesProduced*/ !probeVolumes.empty(), runCollision,
        /*navigationProduced*/ navigationArtifact.has_value(),
        priorIndex.Find(sourceRel));
    // A navigation step that ran and produced nothing (no settings, no
    // geometry) supersedes the prior file rather than preserving a stale one.
    if (runNavigation && !navigationArtifact.has_value())
    {
        plan.Navigation = FamilyPublication::Absent;
        plan.PreservedNavigation.reset();
        plan.WithdrawNavigation = true;
    }
    std::string preserveError;
    if (!plan.ValidatePreserved(assetsRoot, &preserveError))
    {
        result.Error = "CookDocument: " + preserveError;
        return result;
    }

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
    // comes from Direct and Indirect lights against the same occlusion BVH;
    // the runtime locates the file by the cooked-scene path convention.
    if (!probeVolumes.empty())
    {
        if (!BakeDocumentProbes(ctx, snapshot, occlusionBvh, linkedDomains, reuse,
                                probeArtifact))
            return result;
    }

    // Families the profile keeps but this cook does not rebake: re-emit their
    // references and carry the prior published artifacts forward.
    ApplyPreservedPublication(plan, catalog, cellEntities);

    if (!WriteCookedSceneArtifacts(ctx, std::move(snapshot.PassthroughScene),
                                   pendingMeshes, cellEntities, collisionEntries,
                                   runCollision, snapshot.Presentation))
        return result;

    if (!StageDocumentIndex(ctx, sourceRel, geometryHash, runReferencedAssets,
                            std::move(pendingImports), snapshot.ComposedFrom))
        return result;

    result.CellCount = cells.size();
    if (!StageDocumentReceipt(ctx, sourceRel, geometryHash, profile, fingerprints,
                              reuse, plan, directLightmapArtifact,
                              ambientOcclusionArtifact, probeArtifact, hasCachedReceipt,
                              cachedReceipt))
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

    result.Success = true;
    result.CookedScenePath = paths.Scene;
    result.ContentHash = geometryHash;
    result.CellCount = cells.size();
    progress.Finish();
    return result;
}

namespace
{
    DocumentCookResult MountPublishedScene(DocumentCookResult result, const std::filesystem::path& assetsRoot,
                                           RuntimeAssets* assets)
    {
        if (result.Success && assets != nullptr)
            MountCookedScene(ResolveContentRoot(assetsRoot), *assets, result.CookedScenePath);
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

    // The live document's real location names the cook (prefabs/ cooks under
    // prefabs/); an unsaved document falls back to the levels/ convention.
    std::string sourceRel = "levels/" + std::string(levelName) + ".sscene";
    if (const std::string assetPath = liveDocument.SourceAssetPath();
        assetPath.starts_with(kAssetPathPrefix))
    {
        sourceRel = assetPath.substr(sizeof("asset://") - 1);
    }
    return MountPublishedScene(ExecuteDocumentCook(std::move(*input), levelName, sourceRel, assetsRoot, logging),
                               assetsRoot, assets);
}
