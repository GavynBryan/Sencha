#include "DecalCook.h"

#include "DecalCookInput.h"
#include "DecalReceiver.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"
#include "RenderMeshArtifact.h"

#include <assets/static_mesh/MeshTriangles.h>
#include <render/SectionsByMaterial.h>
#include <render/StaticMeshComponent.h>

#include <algorithm>
#include <deque>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
    // A cell of brushes or a placed mesh.
    struct CookReceiver
    {
        DecalReceiver Receiver;
        const MeshGeometry& Geometry;
        const DecalMesh* Mesh = nullptr; // null for a cell
    };

    std::vector<CookReceiver> ReceiversOf(const DecalCookInput& decals, std::span<const PendingCellMesh> cells)
    {
        const auto takesNone = [&](const AssetRef& material) {
            return decals.BrushMaterialsThatTakeNoDecals.contains(material.Path);
        };
        std::vector<CookReceiver> receivers;
        for (const PendingCellMesh& cell : cells)
            receivers.push_back({ .Receiver = { .LocalBounds = cell.Geometry.LocalBounds,
                                                .ToWorld = Transform3f::Translation(cell.Origin),
                                                .Sections = SectionsWithout(cell.Geometry, cell.Materials, takesNone),
                                                .PlacedMesh = {},
                                                .MovedByPhysics = false },
                                  .Geometry = cell.Geometry });
        for (const DecalMesh& mesh : decals.Meshes)
            receivers.push_back({ .Receiver = mesh.Receiver, .Geometry = *mesh.Geometry, .Mesh = &mesh });
        return receivers;
    }

    // Marks in `laid` the decals some of which lies on the receiver.
    std::vector<DecalMeshPart> CutDecalsOutOf(const CookReceiver& from, const DecalCookInput& decals,
                                              std::vector<bool>& laid)
    {
        std::optional<MeshTriangles> triangles;
        std::deque<DecalGeometry> geometries;
        std::vector<DecalCut> cuts;
        for (std::size_t i = 0; i < decals.Decals.size(); ++i)
        {
            const DecalPlacement& decal = decals.Decals[i].Placement;
            if (!MayLieOn(decal, from.Receiver))
                continue;
            if (!triangles.has_value())
                triangles.emplace(from.Geometry);
            DecalGeometry cut = ClipMeshToDecalBox(*triangles, from.Receiver.Sections, from.Receiver.ToWorld, decal.Box);
            if (cut.Indices.empty())
                continue;
            laid[i] = true;
            cuts.push_back({ .Decal = &decal, .Geometry = &geometries.emplace_back(std::move(cut)) });
        }
        return MeshesOfDecals(cuts);
    }

    std::vector<AssetRef> MaterialsOf(const DecalMeshPart& part, const DecalCookInput& decals)
    {
        std::vector<AssetRef> materials;
        for (const DecalPlacement* slot : part.Slots)
            materials.push_back(std::ranges::find(decals.Decals, slot->Entity, [](const PlacedDecal& decal) {
                                    return decal.Placement.Entity;
                                })->Material);
        return materials;
    }

    // A decal on a placed mesh is that entity's child, in its space, and copies its lightmap scale and bias. One on
    // a cell needs neither: a cell's lightmap coordinates are already those of the whole atlas.
    void AddDecalEntity(const CookReceiver& receiver, JsonValue::Object component, JsonValue& scene)
    {
        JsonValue::Array& entities = scene.Find("entities")->AsArray();
        if (receiver.Mesh == nullptr)
        {
            entities.push_back(StaticMeshEntityAt(receiver.Receiver.ToWorld.Position, std::move(component)));
            return;
        }
        const std::uint32_t parent = receiver.Mesh->SceneEntityIndex;
        if (const JsonValue* scaleBias = SceneEntityComponents(scene, parent)
                                             ->Find(TypeSchema<StaticMeshComponent>::Name)
                                             ->Find("lightmap_scale_bias"))
            component.emplace_back("lightmap_scale_bias", *scaleBias);
        scene.Find("hierarchy")->AsArray().push_back(JsonValue(JsonValue::Object{
            { "child", JsonValue(static_cast<double>(entities.size())) },
            { "parent", JsonValue(static_cast<double>(parent)) },
        }));
        entities.push_back(StaticMeshEntityAt(Vec3d::Zero(), std::move(component)));
    }

    bool EmitPart(const DocumentCookContext& ctx, const CookReceiver& receiver, DecalMeshPart part,
                  std::vector<AssetRef> materials, JsonValue& scene)
    {
        RenderMeshArtifact mesh = StageRenderMesh(ctx, std::move(part.Geometry), std::move(materials),
                                                  std::format("decals_{}", scene.Find("entities")->Size()));
        if (!WriteRenderMesh(ctx, mesh.Staged, mesh.Geometry))
            return false;
        mesh.Component.emplace_back("cast_shadows", JsonValue(false));
        mesh.Component.emplace_back("affects_baked_lighting", JsonValue(false));
        mesh.Component.emplace_back("decal_order", JsonValue(static_cast<double>(part.Order)));
        AddDecalEntity(receiver, std::move(mesh.Component), scene);
        return true;
    }

    // Notes each order that took more than one part.
    void NoteCrowdedOrders(std::span<const DecalMeshPart> parts, std::vector<std::int32_t>& crowded)
    {
        for (std::size_t i = 1; i < parts.size(); ++i)
            if (parts[i].Order == parts[i - 1].Order && std::ranges::find(crowded, parts[i].Order) == crowded.end())
                crowded.push_back(parts[i].Order);
    }
}

bool EmitDecals(const DocumentCookContext& ctx, const DecalCookInput& decals, std::span<const PendingCellMesh> cells,
                JsonValue& scene)
{
    if (decals.Decals.empty())
        return true;
    std::vector<bool> laid(decals.Decals.size());
    for (const CookReceiver& receiver : ReceiversOf(decals, cells))
    {
        std::vector<DecalMeshPart> parts = CutDecalsOutOf(receiver, decals, laid);
        NoteCrowdedOrders(parts, ctx.Result.CrowdedDecalOrders);
        for (DecalMeshPart& part : parts)
        {
            std::vector<AssetRef> materials = MaterialsOf(part, decals);
            if (!EmitPart(ctx, receiver, std::move(part), std::move(materials), scene))
                return false;
        }
    }
    for (std::size_t i = 0; i < laid.size(); ++i)
        if (!laid[i])
            ctx.Result.DecalsOnNothing.push_back(static_cast<std::uint32_t>(i));
    ReportDecals(decals, ctx.Result);
    return true;
}

void ReportDecals(const DecalCookInput& decals, DocumentCookResult& result)
{
    const auto warn = [&](std::string_view rule, std::string message) {
        result.Diagnostics.push_back({ .Severity = CookDiagnosticSeverity::Warning,
                                       .Rule = std::string(rule),
                                       .Message = std::move(message) });
    };
    for (const std::uint32_t i : result.DecalsOnNothing)
    {
        if (i >= decals.Decals.size())
            continue;
        const bool isHung = decals.Decals[i].Placement.OnlyOnMesh.IsValid();
        warn("decal.on_nothing",
             std::format("{} lies on nothing: {} inside its box faces it and takes decals", decals.Decals[i].Label,
                         isHung ? "no part of the mesh it hangs from" : "no still surface"));
    }
    for (const std::int32_t order : result.CrowdedDecalOrders)
        warn("decal.crowded_order",
             std::format("the decals of order {} on one surface change material more often than the {} sections of a "
                         "mesh allow, so which of them lies on top is not certain; give some another order",
                         order, kMaxMeshSections));
}
