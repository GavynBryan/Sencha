#include "DecalCook.h"

#include "DecalCookInput.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"
#include "RenderMeshArtifact.h"
#include "SectionsByMaterial.h"

#include <assets/cook/MeshCook.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/MeshValidation.h>
#include <render/DecalClip.h>
#include <render/StaticMeshComponent.h>

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace
{
    // A cell of brushes or a placed mesh, as decals see it.
    struct DecalReceiver
    {
        const MeshGeometry& Geometry;
        Transform3f ToWorld;
        std::uint32_t Sections = 0; // that take decals, one bit each
        const DecalMesh* Mesh = nullptr; // null for a cell
    };

    // Decals of one material that follow one another, drawn by one section.
    struct DecalRun
    {
        AssetRef Material;
        std::vector<StaticMeshVertex> Vertices;
        std::vector<std::uint32_t> Indices;
    };

    using RunsByOrder = std::map<std::int32_t, std::vector<DecalRun>>;

    std::vector<DecalReceiver> ReceiversOf(const DecalCookInput& decals, std::span<const PendingCellMesh> cells)
    {
        const auto takesNone = [&](const AssetRef& material) {
            return decals.BrushMaterialsThatTakeNoDecals.contains(material.Path);
        };
        std::vector<DecalReceiver> receivers;
        for (const PendingCellMesh& cell : cells)
            receivers.push_back({ .Geometry = cell.Geometry,
                                  .ToWorld = Transform3f::Translation(cell.Origin),
                                  .Sections = SectionsWithout(cell.Geometry, cell.Materials, takesNone) });
        for (const DecalMesh& mesh : decals.Meshes)
            receivers.push_back(
                { .Geometry = *mesh.Geometry, .ToWorld = mesh.ToWorld, .Sections = mesh.Sections, .Mesh = &mesh });
        return receivers;
    }

    bool MayLieOn(const PlacedDecal& decal, const DecalReceiver& receiver, const DecalCookInput& decals)
    {
        if (decal.OnlyOnMesh.has_value())
            return receiver.Mesh == &decals.Meshes[*decal.OnlyOnMesh];
        return receiver.Mesh == nullptr || receiver.Mesh->StandsStill;
    }

    void AppendToRuns(std::vector<DecalRun>& runs, const AssetRef& material, const DecalGeometry& decal)
    {
        if (runs.empty() || runs.back().Material.Path != material.Path)
            runs.push_back({ .Material = material, .Vertices = {}, .Indices = {} });
        DecalRun& run = runs.back();
        const auto first = static_cast<std::uint32_t>(run.Vertices.size());
        run.Vertices.insert(run.Vertices.end(), decal.Vertices.begin(), decal.Vertices.end());
        for (const std::uint32_t index : decal.Indices)
            run.Indices.push_back(first + index);
    }

    // In document order within each order. Marks in `laid` the decals some of which lies on the receiver.
    RunsByOrder CutOutOf(const DecalReceiver& receiver, const DecalCookInput& decals, std::vector<bool>& laid)
    {
        RunsByOrder runs;
        std::optional<MeshTriangles> triangles;
        for (std::size_t i = 0; i < decals.Decals.size(); ++i)
        {
            const PlacedDecal& decal = decals.Decals[i];
            const Aabb3d bounds = BoundsInSurfaceSpace(decal.Box, receiver.ToWorld);
            if (!MayLieOn(decal, receiver, decals) || !receiver.Geometry.LocalBounds.Intersects(bounds))
                continue;
            if (!triangles.has_value())
                triangles.emplace(receiver.Geometry);
            CopiedTriangles nearby;
            triangles->AppendMeeting(bounds, receiver.Sections, nearby);
            const DecalGeometry cut = ClipToDecalBox(
                { .Vertices = nearby.Vertices, .Indices = nearby.Indices, .ToWorld = receiver.ToWorld }, decal.Box);
            if (cut.Indices.empty())
                continue;
            laid[i] = true;
            AppendToRuns(runs[decal.Order], decal.Material, cut);
        }
        return runs;
    }

    std::pair<MeshGeometry, std::vector<AssetRef>> MeshOfRuns(std::span<DecalRun> runs)
    {
        MeshGeometry geometry;
        std::vector<AssetRef> materials;
        for (DecalRun& run : runs)
        {
            WeldIdenticalVertices(run.Vertices, run.Indices);
            AppendMeshSection(geometry, run.Vertices, run.Indices, static_cast<std::uint32_t>(materials.size()));
            materials.push_back(run.Material);
        }
        RecomputeMeshBounds(geometry);
        return { std::move(geometry), std::move(materials) };
    }

    // A decal on a placed mesh is that entity's child, in its space, and copies its lightmap scale and bias. One on
    // a cell needs neither: a cell's lightmap coordinates are already those of the whole atlas.
    void AddDecalEntity(const DecalReceiver& receiver, JsonValue::Object component, JsonValue& scene)
    {
        JsonValue::Array& entities = scene.Find("entities")->AsArray();
        if (receiver.Mesh == nullptr)
        {
            entities.push_back(StaticMeshEntityAt(receiver.ToWorld.Position, std::move(component)));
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

    bool EmitOrder(const DocumentCookContext& ctx, const DecalReceiver& receiver, std::int32_t order,
                   std::span<DecalRun> runs, JsonValue& scene)
    {
        std::vector<std::int32_t>& crowded = ctx.Result.CrowdedDecalOrders;
        if (runs.size() > kMaxMeshSections && std::ranges::find(crowded, order) == crowded.end())
            crowded.push_back(order);
        for (; !runs.empty(); runs = runs.subspan(std::min(runs.size(), kMaxMeshSections)))
        {
            auto [geometry, materials] = MeshOfRuns(runs.first(std::min(runs.size(), kMaxMeshSections)));
            RenderMeshArtifact mesh = StageRenderMesh(ctx, std::move(geometry), std::move(materials),
                                                      std::format("decals_{}", scene.Find("entities")->Size()));
            if (!WriteRenderMesh(ctx, mesh.Staged, mesh.Geometry))
                return false;
            mesh.Component.emplace_back("cast_shadows", JsonValue(false));
            mesh.Component.emplace_back("affects_baked_lighting", JsonValue(false));
            mesh.Component.emplace_back("decal_order", JsonValue(static_cast<double>(order)));
            AddDecalEntity(receiver, std::move(mesh.Component), scene);
        }
        return true;
    }
}

bool EmitDecals(const DocumentCookContext& ctx, const DecalCookInput& decals, std::span<const PendingCellMesh> cells,
                JsonValue& scene)
{
    if (decals.Decals.empty())
        return true;
    std::vector<bool> laid(decals.Decals.size());
    for (const DecalReceiver& receiver : ReceiversOf(decals, cells))
        for (auto& [order, runs] : CutOutOf(receiver, decals, laid))
            if (!EmitOrder(ctx, receiver, order, runs, scene))
                return false;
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
        if (i < decals.Decals.size())
            warn("decal.on_nothing",
                 std::format("{} lies on nothing: {} inside its box faces it and takes decals", decals.Decals[i].Label,
                             decals.Decals[i].OnlyOnMesh ? "no part of the mesh it hangs from" : "no still surface"));
    for (const std::int32_t order : result.CrowdedDecalOrders)
        warn("decal.crowded_order",
             std::format("the decals of order {} on one surface change material more often than the {} sections of a "
                         "mesh allow, so which of them lies on top is not certain; give some another order",
                         order, kMaxMeshSections));
}
