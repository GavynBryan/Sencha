#include "RenderMeshArtifact.h"

#include "CookArtifactTransaction.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCook.h"
#include "DocumentCookContext.h"

#include <assets/static_mesh/MeshSerializer.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRef.h>

#include <string>
#include <system_error>
#include <utility>
#include <vector>

std::optional<RenderMeshArtifact> StageRenderMesh(const DocumentCookContext& ctx, std::span<const CookFace> faces,
                                                  std::string_view name)
{
    const std::vector<AssetRef> materials = CollectMaterialOrder(faces);
    RenderMeshArtifact mesh;
    std::string bakeError;
    if (!BakeBrushFacesToStaticMesh(faces, materials, mesh.Geometry, &bakeError))
    {
        ctx.Result.Error = "CookDocument: " + bakeError;
        return std::nullopt;
    }

    const std::string relative = std::string(ctx.Stem()) + "/" + std::string(name) + ".smesh";
    const std::string assetPath = AssetPathOf(relative);
    const std::string cookedPath = ".cooked/" + relative;
    mesh.Staged = ctx.Transaction.Stage(ctx.AssetsRoot / cookedPath);
    std::error_code ec;
    std::filesystem::create_directories(mesh.Staged.parent_path(), ec);

    ctx.Catalog.AddMesh(assetPath, cookedPath);
    ctx.Result.GeneratedMeshPaths.push_back(assetPath);
    // Bare asset:// paths; WriteCookedScene stamps the ones the id map knows.
    JsonValue::Array materialPaths;
    materialPaths.reserve(materials.size());
    for (const AssetRef& material : materials)
    {
        ctx.Catalog.AddMaterial(material.Path);
        materialPaths.push_back(JsonValue(material.Path));
    }

    mesh.Component = JsonValue::Object{
        { "mesh", JsonValue(assetPath) },
        { "materials", JsonValue(std::move(materialPaths)) },
        { "visible", JsonValue(true) },
        { "layer_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
        { "section_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
    };
    return mesh;
}

bool WriteRenderMesh(const DocumentCookContext& ctx, const std::filesystem::path& staged, const MeshGeometry& geometry)
{
    if (MeshSerializer(ctx.Logging).WriteToFile(staged.generic_string(), geometry))
        return true;
    ctx.Result.Error = "CookDocument: could not write mesh '" + staged.generic_string() + "'";
    return false;
}
