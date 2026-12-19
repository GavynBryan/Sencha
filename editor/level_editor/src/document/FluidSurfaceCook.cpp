#include "FluidSurfaceCook.h"

#include "BrushCookInput.h"
#include "DocumentCook.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"
#include "EditorScene.h"
#include "RenderMeshArtifact.h"

#include <physics/components/FluidVolume.h>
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
}

bool IsFluidBrush(const EditorScene& scene, EntityId entity)
{
    return scene.GetRegistry().Components.TryGetIfRegistered<FluidVolume>(entity) != nullptr
        && scene.TryGetBrush(entity) != nullptr && scene.IsEntityEffectivelyVisible(entity);
}

std::vector<CookFace> CookFluidSurfaceFaces(const EditorScene& scene, EntityId volume,
                                            const BrushEvaluationPolicy& policy, const AssetRef& levelDefault,
                                            std::string& reason)
{
    const BrushEvaluated* evaluated = scene.TryGetBrushPieces(volume, policy);
    const Transform3f* world = scene.TryGetWorldTransform(volume);
    if (evaluated == nullptr || world == nullptr)
    {
        reason = "it has no brush geometry";
        return {};
    }

    const World& components = scene.GetRegistry().Components;
    if (components.TryGetIfRegistered<StaticMeshComponent>(volume) != nullptr)
    {
        reason = "its entity already has a Static Mesh, where the surface would go";
        return {};
    }

    std::vector<CookFace> faces;
    for (const BrushPiece& piece : evaluated->Pieces)
        std::ranges::move(CollectBrushGeometry(*piece.Mesh, piece.Placement, levelDefault).Faces,
                          std::back_inserter(faces));

    const Vec3d up = GravityOf(components).Up;
    const auto heightOf = [&](const StaticMeshVertex& vertex) { return world->TransformPoint(vertex.Position).Dot(up); };
    float highest = std::numeric_limits<float>::lowest();
    for (const CookFace& face : faces)
        for (const StaticMeshVertex& vertex : face.Triangles)
            highest = std::max(highest, heightOf(vertex));
    std::erase_if(faces, [&](const CookFace& face) {
        return std::ranges::any_of(face.Triangles, [&](const StaticMeshVertex& vertex) {
            return heightOf(vertex) < highest - kLevelTolerance;
        });
    });
    if (faces.empty())
        reason = "its top is not level, and the surface of a fluid always is";
    return faces;
}

bool EmitFluidSurfaces(const DocumentCookContext& ctx, std::span<const FluidSurface> surfaces, JsonValue& scene)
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
            StageRenderMesh(ctx, surfaces[i].Faces, "fluid_surface_" + std::to_string(i));
        if (!mesh || !WriteRenderMesh(ctx, mesh->Staged, mesh->Geometry))
            return false;
        mesh->Component.emplace_back("cast_shadows", JsonValue(false));
        components->AsObject().emplace_back(std::string(TypeSchema<StaticMeshComponent>::Name),
                                            JsonValue(std::move(mesh->Component)));
    }
    return true;
}
