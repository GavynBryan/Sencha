#include "CookedSceneAssembly.h"

#include "CookArtifactTransaction.h"
#include "CookGraph.h"
#include "CookStepCache.h"
#include "CookStepProgress.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"
#include "DocumentSerialization.h"
#include "FluidSurfaceCook.h"
#include "RenderMeshArtifact.h"

#include <core/assets/AssetPath.h>
#include <assets/cook/SceneCookOutput.h>
#include <assets/cook/SourceRoots.h>
#include <world/scene/SmapFormat.h>

#include <string>
#include <string_view>
#include <system_error>
#include <utility>

bool WriteCookedSceneArtifacts(const DocumentCookContext& ctx,
                               DocumentCookSnapshot& snapshot,
                               const std::vector<PendingCellMesh>& meshes,
                               JsonValue::Array& cellEntities,
                               const SmapSidecars& sidecars)
{
    const DocumentArtifactCatalog& catalog = ctx.Catalog;
    const DocumentCookPaths& paths = ctx.Paths;
    const std::filesystem::path& assetsRoot = ctx.AssetsRoot;
    CookArtifactTransaction& transaction = ctx.Transaction;
    CookStepProgress& progress = ctx.Progress;
    DocumentCookResult& result = ctx.Result;

    for (const PendingCellMesh& pending : meshes)
        if (!WriteRenderMesh(ctx, pending.Physical, pending.Geometry))
            return false;

    JsonValue cooked = std::move(snapshot.PassthroughScene);
    progress.Begin(DocumentCookStepIds::CookedScene);
    if (!EmitFluidSurfaces(ctx, snapshot.FluidSurfaces, cooked))
        return false;
    bool appended = false;
    if (cooked.IsObject())
        for (auto& [key, value] : cooked.AsObject())
            if (key == "entities" && value.IsArray())
            {
                for (JsonValue& cellEntity : cellEntities)
                    value.AsArray().push_back(std::move(cellEntity));
                appended = true;
                break;
            }
    if (!appended)
    {
        result.Error = "CookDocument: assembled scene has no entities array";
        return false;
    }
    progress.Complete();
    if (progress.Cancelled(result))
        return false;

    std::error_code ec;
    // The stem carries the source's directory, so the .smap's own parent is
    // the directory to guarantee, not the cooked root.
    std::filesystem::create_directories(paths.Scene.parent_path(), ec);

    // asset:// resolution: Generated cell meshes live under .cooked/; every other
    // ref (materials, their textures) is an authored asset, the project's or the engine's.
    const SourceRoots sources(assetsRoot);
    const auto physicalPathFor =
        [&assetsRoot, &sources, &catalog, &transaction](
            std::string_view assetPath) -> std::filesystem::path {
            const std::string rel(ContentRelativePath(assetPath));
            if (catalog.IsGenerated(assetPath))
            {
                // A preserved generated asset already exists in the active tree;
                // staging it would register an unwritten file the commit rejects.
                if (catalog.IsPreserved(".cooked/" + rel))
                    return assetsRoot / ".cooked" / rel;
                return transaction.Stage(assetsRoot / ".cooked" / rel);
            }
            const std::filesystem::path authored = sources.Find(rel);
            return authored.empty() ? assetsRoot / rel : authored;
        };

    std::string cookError;
    if (!WriteCookedScene(cooked, catalog.SceneRefs(), sidecars, snapshot.Presentation,
            EditorSceneSerializers(), physicalPathFor, transaction.Stage(paths.Scene), &cookError))
    {
        result.Error = "CookDocument: " + cookError;
        return false;
    }
    const std::string sceneRel = paths.Stem + ".smap";
    ctx.Catalog.AddScene(AssetPathOf(sceneRel), ".cooked/" + sceneRel);
    return true;
}
