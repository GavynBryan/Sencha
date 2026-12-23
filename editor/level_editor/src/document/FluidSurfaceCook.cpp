#include "FluidSurfaceCook.h"

#include "BrushCookInput.h"
#include "DocumentCook.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"
#include "EditorScene.h"
#include "FluidSurfaceGrid.h"
#include "RenderMeshArtifact.h"

#include <physics/components/FluidVolume.h>
#include <render/EngineMaterialShaders.h>
#include <render/StaticMeshComponent.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

namespace
{
    // How far below the volume's highest point a corner still counts as level with it.
    constexpr float kLevelTolerance = 0.001f;

    // The faces of a volume's brush that are level with its highest point.
    std::vector<CookFace> LevelTopOf(const BrushEvaluated& brush, const Transform3f& world, const Vec3d& up,
                                     const AssetRef& levelDefault)
    {
        std::vector<CookFace> faces;
        for (const BrushPiece& piece : brush.Pieces)
            std::ranges::move(CollectBrushGeometry(*piece.Mesh, piece.Placement, levelDefault).Faces,
                              std::back_inserter(faces));

        const auto heightOf = [&](const StaticMeshVertex& vertex) { return world.TransformPoint(vertex.Position).Dot(up); };
        float highest = std::numeric_limits<float>::lowest();
        for (const CookFace& face : faces)
            for (const StaticMeshVertex& vertex : face.Triangles)
                highest = std::max(highest, heightOf(vertex));
        std::erase_if(faces, [&](const CookFace& face) {
            return std::ranges::any_of(face.Triangles, [&](const StaticMeshVertex& vertex) {
                return heightOf(vertex) < highest - kLevelTolerance;
            });
        });
        return faces;
    }
}

bool IsFluidBrush(const EditorScene& scene, EntityId entity)
{
    return scene.GetRegistry().Components.TryGetIfRegistered<FluidVolume>(entity) != nullptr
        && scene.TryGetBrush(entity) != nullptr && scene.IsEntityEffectivelyVisible(entity);
}

FluidSurface FluidSurfaceOf(const EditorScene& scene, EntityId volume, const BrushEvaluationPolicy& policy,
                            const AssetRef& levelDefault)
{
    const BrushEvaluated* evaluated = scene.TryGetBrushPieces(volume, policy);
    const Transform3f* world = scene.TryGetWorldTransform(volume);
    if (evaluated == nullptr || world == nullptr)
        return { .Refusal = "it has no brush geometry" };

    const World& components = scene.GetRegistry().Components;
    if (components.TryGetIfRegistered<StaticMeshComponent>(volume) != nullptr)
        return { .Refusal = "its entity already has a Static Mesh, where the surface would go" };

    FluidSurface surface{ .ToWorld = *world, .Up = WorldGravityOf(components).Up };
    surface.Faces = LevelTopOf(*evaluated, *world, surface.Up, levelDefault);
    if (surface.Faces.empty())
        return { .Refusal = "its top is not level, and the surface of a fluid always is" };
    if (const FluidVolume* fluid = components.TryGetIfRegistered<FluidVolume>(volume))
        surface.Cell = CellFor(surface.Faces, surface.ToWorld, fluid->SurfaceCell);
    return surface;
}

std::vector<CookFace> CutFluidSurface(const FluidSurface& surface)
{
    return surface.Cell > 0.0f ? CutIntoCells(surface.Faces, surface.ToWorld, surface.Up, surface.Cell)
                               : surface.Faces;
}

Aabb3d BoundsWithWaves(const FluidSurface& surface)
{
    const Vec3d rise = surface.ToWorld.InverseTransformVector(surface.Up * kFluidWaveReach);
    Aabb3d bounds = Aabb3d::Empty();
    for (const CookFace& face : surface.Faces)
        for (const StaticMeshVertex& vertex : face.Triangles)
        {
            bounds.ExpandToInclude(vertex.Position + rise);
            bounds.ExpandToInclude(vertex.Position - rise);
        }
    return bounds;
}

bool EmitFluidSurfaces(const DocumentCookContext& ctx, std::span<const FluidSurfaceCookInput> surfaces, JsonValue& scene)
{
    for (std::size_t i = 0; i < surfaces.size(); ++i)
    {
        JsonValue* components = SceneEntityComponents(scene, surfaces[i].SceneEntityIndex);
        if (components == nullptr)
        {
            ctx.Result.Error = "CookDocument: a fluid surface names no entity of the scene";
            return false;
        }
        std::optional<RenderMeshArtifact> mesh =
            StageRenderMesh(ctx, CutFluidSurface(surfaces[i].Surface), "fluid_surface_" + std::to_string(i));
        if (!mesh)
            return false;
        mesh->Geometry.LocalBounds = BoundsWithWaves(surfaces[i].Surface);
        if (!WriteRenderMesh(ctx, mesh->Staged, mesh->Geometry))
            return false;
        mesh->Component.emplace_back("cast_shadows", JsonValue(false));
        components->AsObject().emplace_back(std::string(TypeSchema<StaticMeshComponent>::Name),
                                            JsonValue(std::move(mesh->Component)));
    }
    return true;
}
