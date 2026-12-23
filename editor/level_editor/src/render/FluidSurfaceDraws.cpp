#include "FluidSurfaceDraws.h"

#include "document/BrushCookInput.h"
#include "document/EditorScene.h"
#include "document/FluidSurfaceCook.h"
#include "document/FluidSurfaceGrid.h"

#include <assets/cook/BrushGeometryCook.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbTransform.h>
#include <physics/components/FluidVolume.h>
#include <render/StaticMeshComponent.h>
#include <world/WorldGravity.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace
{
    std::optional<FluidSurfaceDraws::Source> SourceOf(const EditorScene& scene, EntityId entity,
                                                      const AssetRef& levelDefault)
    {
        const World& world = scene.GetRegistry().Components;
        if (!IsFluidBrush(scene, entity) || !CookSettingsOf(world, entity).VisibleInGame)
            return std::nullopt;
        std::optional<BrushPlacementKey> shape = scene.PlacementFacts().KeyOf(entity);
        const BrushEvaluated* evaluated = scene.TryGetBrushPieces(entity);
        if (!shape.has_value() || evaluated == nullptr)
            return std::nullopt;
        shape->World.Position = Vec3d::Zero();
        return FluidSurfaceDraws::Source{
            .Shape = *shape,
            .Content = BrushEvaluatedMeshesSignature(*evaluated),
            .LevelDefault = levelDefault.Path,
            .Up = WorldGravityOf(world).Up,
            .SurfaceCell = world.TryGet<FluidVolume>(entity)->SurfaceCell,
            .AlreadyDrawsAMesh = world.TryGetIfRegistered<StaticMeshComponent>(entity) != nullptr,
        };
    }

    bool IsStillOnItsGrid(const FluidSurfaceDraws::Surface& drawn, const Vec3d& position)
    {
        const bool drawsNothing = !drawn.Baked.Handle.IsValid();
        return drawsNothing || MovesByWholeCells(position - drawn.CutAt, drawn.From.Up, drawn.Cell);
    }
}

FluidSurfaceDraws::FluidSurfaceDraws(BrushBakeCache& bakes)
    : Bakes(bakes)
{
}

FluidSurfaceDraws::~FluidSurfaceDraws()
{
    for (const Surface& surface : Drawn)
        Bakes.Release(surface.Baked);
}

FluidSurfaceDraws::Surface FluidSurfaceDraws::BakeSurface(const FluidSurface& surface)
{
    Surface drawn{ .Baked = Bakes.BakeFaces(CutFluidSurface(surface)),
                   .Cell = surface.Cell,
                   .CutAt = surface.ToWorld.Position };
    if (drawn.Baked.Handle.IsValid())
        drawn.Baked.LocalBounds = BoundsWithWaves(surface);
    return drawn;
}

bool FluidSurfaceDraws::Refresh(const EditorScene& scene, const AssetRef& levelDefault)
{
    std::vector<Surface> before = std::move(Drawn);
    Drawn.clear();
    bool changed = false;
    for (const EntityId entity : scene.GetAllEntities())
    {
        const std::optional<Source> source = SourceOf(scene, entity, levelDefault);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (!source.has_value() || transform == nullptr)
            continue;

        Surface surface;
        const auto kept = std::ranges::find_if(before, [&](const Surface& drawn) {
            return drawn.From == *source && IsStillOnItsGrid(drawn, transform->Position);
        });
        if (kept != before.end())
        {
            surface = std::move(*kept);
            before.erase(kept);
        }
        else
        {
            surface = BakeSurface(FluidSurfaceOf(scene, entity, scene.InteractiveEvaluationPolicy(), levelDefault));
            surface.From = *source;
            changed = true;
        }
        const Mat4 world = transform->ToMat4();
        changed = changed || world != surface.World;
        surface.World = world;
        surface.WorldBounds = TransformAabb(surface.Baked.LocalBounds, world);
        Drawn.push_back(std::move(surface));
    }
    for (const Surface& gone : before)
        Bakes.Release(gone.Baked);
    return changed || !before.empty();
}
