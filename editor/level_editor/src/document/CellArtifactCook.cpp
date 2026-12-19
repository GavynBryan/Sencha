#include "CellArtifactCook.h"

#include "CookArtifactTransaction.h"
#include "CookStepProgress.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"

#include <core/assets/AssetPath.h>
#include <assets/cook/BrushGeometryCook.h>
#include <core/assets/AssetRef.h>
#include <project/CookProfile.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

namespace
{
    constexpr std::string_view kCellComponentKeys[] = { TypeSchema<LocalTransform>::Name,
                                                         TypeSchema<StaticMeshComponent>::Name };

    std::string CellBase(const Vec3i& coord)
    {
        return "cell_" + std::to_string(coord.X) + "_" + std::to_string(coord.Y)
            + "_" + std::to_string(coord.Z);
    }

    std::string CellName(const Vec3i& coord) { return CellBase(coord) + ".smesh"; }

    // The cooked StaticMesh entity JSON for one cell: a Transform at the cell
    // origin plus a StaticMesh referencing the cell mesh and its per-section
    // materials (bare asset:// paths; WriteCookedScene stamps the ones the id
    // map knows).
    JsonValue BuildCellEntity(const Vec3d& origin, std::string_view meshPath,
                              std::span<const AssetRef> materials)
    {
        JsonValue::Object local{
            { "position", JsonValue(JsonValue::Array{
                JsonValue(static_cast<double>(origin.X)),
                JsonValue(static_cast<double>(origin.Y)),
                JsonValue(static_cast<double>(origin.Z)) }) },
            { "rotation", JsonValue(JsonValue::Array{
                JsonValue(0.0), JsonValue(0.0), JsonValue(0.0), JsonValue(1.0) }) },
            { "scale", JsonValue(JsonValue::Array{
                JsonValue(1.0), JsonValue(1.0), JsonValue(1.0) }) },
        };

        JsonValue::Array materialPaths;
        materialPaths.reserve(materials.size());
        for (const AssetRef& material : materials)
            materialPaths.push_back(JsonValue(material.Path));

        JsonValue::Object staticMesh{
            { "mesh", JsonValue(std::string(meshPath)) },
            { "materials", JsonValue(std::move(materialPaths)) },
            { "visible", JsonValue(true) },
            { "layer_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
            { "section_mask", JsonValue(static_cast<double>(0xFFFFFFFFu)) },
        };

        return JsonValue(JsonValue::Object{
            { "components", JsonValue(JsonValue::Object{
                { std::string(kCellComponentKeys[0]),
                  JsonValue(JsonValue::Object{ { "local", JsonValue(std::move(local)) } }) },
                { std::string(kCellComponentKeys[1]), JsonValue(std::move(staticMesh)) },
            }) },
        });
    }
} // namespace

std::span<const std::string_view> CellEntityComponentKeys()
{
    return kCellComponentKeys;
}

bool EmitCellArtifacts(const DocumentCookContext& ctx,
                       const std::vector<BrushCell>& cells,
                       std::vector<PendingCellMesh>& meshes,
                       JsonValue::Array& entities)
{
    const std::filesystem::path& assetsRoot = ctx.AssetsRoot;
    CookArtifactTransaction& transaction = ctx.Transaction;
    DocumentArtifactCatalog& catalog = ctx.Catalog;
    CookStepProgress& progress = ctx.Progress;
    DocumentCookResult& result = ctx.Result;
    const std::string stemStr(ctx.Stem());
    progress.Begin(CookStepIds::RenderMeshes);
    for (const BrushCell& cell : cells)
    {
        if (progress.Cancelled(result))
            return false;
        std::vector<AssetRef> order = CollectMaterialOrder(cell.Faces);

        MeshGeometry geometry;
        std::string bakeError;
        if (!BakeBrushFacesToStaticMesh(cell.Faces, order, geometry, &bakeError))
        {
            result.Error = "CookDocument: " + bakeError;
            return false;
        }

        const std::string cellName = CellName(cell.Coord);
        const std::string meshAssetPath = AssetPathOf(stemStr + "/" + cellName);
        const std::string meshRelPath = ".cooked/" + stemStr + "/" + cellName;
        const std::filesystem::path meshPhysical = assetsRoot / meshRelPath;
        const std::filesystem::path meshStaged = transaction.Stage(meshPhysical);

        std::error_code ec;
        std::filesystem::create_directories(meshStaged.parent_path(), ec);
        meshes.push_back(PendingCellMesh{ meshStaged, std::move(geometry), cell.Origin });

        entities.push_back(BuildCellEntity(cell.Origin, meshAssetPath, order));
        catalog.AddMesh(meshAssetPath, meshRelPath);
        result.GeneratedMeshPaths.push_back(meshAssetPath);
        for (const AssetRef& material : order)
            catalog.AddMaterial(material.Path);
    }
    progress.Complete();
    return true;
}
