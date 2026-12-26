#include "RenderMeshCook.h"

#include "DocumentArtifactCatalog.h"
#include "DocumentCook.h"
#include "DocumentCookContext.h"
#include "DocumentCookOutput.h"

#include <assets/static_mesh/MeshSerializer.h>
#include <core/assets/AssetRef.h>

#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

std::optional<RenderMesh> BakeRenderMesh(const DocumentCookContext& ctx, std::span<const CookFace> faces)
{
    RenderMesh mesh{ .Geometry = {}, .Materials = CollectMaterialOrder(faces) };
    std::string error;
    if (BakeBrushFacesToStaticMesh(faces, mesh.Materials, mesh.Geometry, &error))
        return mesh;
    ctx.Result.Error = "CookDocument: " + error;
    return std::nullopt;
}

std::optional<JsonValue::Object> StageRenderMesh(const DocumentCookContext& ctx, const RenderMesh& mesh,
                                                 std::string_view name)
{
    std::vector<std::byte> smesh;
    if (std::string error; !WriteMeshToBytes(mesh.Geometry, smesh, &error))
    {
        ctx.Result.Error = "CookDocument: " + error;
        return std::nullopt;
    }
    const std::optional<CookedArtifact> staged =
        StageArtifact(ctx, AssetType::StaticMesh, std::format("{}.smesh", name), smesh);
    if (!staged)
        return std::nullopt;
    ctx.Result.GeneratedMeshPaths.push_back(staged->Path);

    // Bare asset:// paths; CompileCookedScene stamps the ones the id map knows.
    JsonValue::Array materialPaths;
    materialPaths.reserve(mesh.Materials.size());
    for (const AssetRef& material : mesh.Materials)
    {
        ctx.Catalog.AddMaterial(material.Path);
        materialPaths.push_back(JsonValue(material.Path));
    }
    return JsonValue::Object{
        { "mesh", JsonValue(staged->Path) },
        { "materials", JsonValue(std::move(materialPaths)) },
        { "visible", JsonValue(true) },
        { "layer_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
        { "section_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
    };
}
