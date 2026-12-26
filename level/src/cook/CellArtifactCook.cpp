#include "CellArtifactCook.h"

#include "CookProfile.h"
#include "CookStepProgress.h"
#include "DocumentCookContext.h"
#include "RenderMeshCook.h"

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
} // namespace

JsonValue StaticMeshEntityAt(const Vec3d& position, JsonValue::Object staticMesh)
{
    JsonValue::Object local{
        { "position", JsonValue(JsonValue::Array{
            JsonValue(static_cast<double>(position.X)),
            JsonValue(static_cast<double>(position.Y)),
            JsonValue(static_cast<double>(position.Z)) }) },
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

std::span<const std::string_view> CellEntityComponentKeys()
{
    return kCellComponentKeys;
}

bool EmitCellArtifacts(const DocumentCookContext& ctx,
                       const std::vector<BrushCell>& cells,
                       std::vector<CellMesh>& meshes,
                       JsonValue::Array& entities)
{
    CookStepProgress& progress = ctx.Progress;
    progress.Begin(CookStepIds::RenderMeshes);
    for (const BrushCell& cell : cells)
    {
        if (progress.Cancelled(ctx.Result))
            return false;
        std::optional<RenderMesh> mesh = BakeRenderMesh(ctx, cell.Faces);
        std::optional<JsonValue::Object> component =
            mesh ? StageRenderMesh(ctx, *mesh, CellName(cell.Coord)) : std::nullopt;
        if (!component)
            return false;
        meshes.push_back(CellMesh{ std::move(mesh->Geometry), std::move(mesh->Materials), cell.Origin });
        entities.push_back(StaticMeshEntityAt(cell.Origin, std::move(*component)));
    }
    progress.Complete();
    return true;
}
