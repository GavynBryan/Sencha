#include "CookedSceneAssembly.h"

#include "CookArtifactTransaction.h"
#include "CookGraph.h"
#include "CookStepProgress.h"
#include "DecalCook.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"
#include "DocumentCookOutput.h"
#include "DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"
#include "FluidSurfaceCook.h"

#include <core/assets/AssetPath.h>
#include <assets/cook/SceneCookOutput.h>
#include <assets/cook/SourceRoots.h>
#include <world/scene/SmapFormat.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

bool WriteCookedSceneArtifacts(const DocumentCookContext& ctx,
                               DocumentCookSnapshot& snapshot,
                               const std::vector<CellMesh>& meshes,
                               JsonValue::Array& cellEntities,
                               const SmapSidecars& sidecars)
{
    const DocumentArtifactCatalog& catalog = ctx.Catalog;
    const std::filesystem::path& assetsRoot = ctx.AssetsRoot;
    CookArtifactTransaction& transaction = ctx.Transaction;
    CookStepProgress& progress = ctx.Progress;
    DocumentCookResult& result = ctx.Result;

    JsonValue cooked = std::move(snapshot.PassthroughScene);
    progress.Begin(DocumentCookStepIds::CookedScene);
    if (!EmitFluidSurfaces(ctx, snapshot.FluidSurfaces, cooked))
        return false;
    JsonValue* entities = cooked.Find("entities");
    if (entities == nullptr || !entities->IsArray())
    {
        result.Error = "CookDocument: assembled scene has no entities array";
        return false;
    }
    std::ranges::move(cellEntities, std::back_inserter(entities->AsArray()));
    if (!EmitDecals(ctx, snapshot.Decals, meshes, cooked))
        return false;
    progress.Complete();
    if (progress.Cancelled(result))
        return false;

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
                const std::string file = CookedFilePath(rel);
                return catalog.IsPreserved(file) ? assetsRoot / file : transaction.Stage(assetsRoot / file);
            }
            const std::filesystem::path authored = sources.Find(rel);
            return authored.empty() ? assetsRoot / rel : authored;
        };

    std::string error;
    std::vector<std::byte> smap;
    if (!CompileCookedScene(cooked, catalog.SceneRefs(), sidecars, snapshot.Presentation, EditorSceneSerializers(),
                            physicalPathFor, smap, &error))
    {
        result.Error = "CookDocument: " + error;
        return false;
    }
    return StageCookedScene(ctx, smap).has_value();
}
