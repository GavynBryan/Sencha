#include "CellArtifactCook.h"

#include "CookStepProgress.h"
#include "DocumentCookContext.h"
#include "RenderMeshArtifact.h"

#include <project/CookProfile.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>

#include <optional>
#include <string>
#include <utility>

namespace
{
    constexpr std::string_view kCellComponentKeys[] = { TypeSchema<LocalTransform>::Name,
                                                         TypeSchema<StaticMeshComponent>::Name };

    std::string CellName(const Vec3i& coord)
    {
        return "cell_" + std::to_string(coord.X) + "_" + std::to_string(coord.Y)
            + "_" + std::to_string(coord.Z);
    }

    // The entity that draws one cell: `staticMesh` placed at the cell origin.
    JsonValue BuildCellEntity(const Vec3d& origin, JsonValue::Object staticMesh)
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
    CookStepProgress& progress = ctx.Progress;
    progress.Begin(CookStepIds::RenderMeshes);
    for (const BrushCell& cell : cells)
    {
        if (progress.Cancelled(ctx.Result))
            return false;
        std::optional<RenderMeshArtifact> mesh = StageRenderMesh(ctx, cell.Faces, CellName(cell.Coord));
        if (!mesh)
            return false;
        meshes.push_back(PendingCellMesh{ std::move(mesh->Staged), std::move(mesh->Geometry),
                                          std::move(mesh->Materials), cell.Origin });
        entities.push_back(BuildCellEntity(cell.Origin, std::move(mesh->Component)));
    }
    progress.Complete();
    return true;
}
