#include "overlay/LightingVolumeStrokes.h"

#include "EditorTheme.h"
#include "render/LineShapes.h"

#include "document/EditorScene.h"

#include <math/spatial/GridTransform3d.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/ReflectionVolumeComponent.h>

#include <algorithm>

namespace
{
// A denser lattice than this stops drawing points (the bounds box remains);
// past a few thousand markers the cloud reads as noise anyway.
constexpr std::uint32_t kMaxDrawnProbes = 4096;
constexpr float kCaptureCrossHalfSize = 0.25f;

void AppendCross(std::vector<ColoredVertex>& marks, const Vec3d& position, float halfSize, const Vec4& color)
{
    const Vec3d axes[3] = { { halfSize, 0.0f, 0.0f },
                            { 0.0f, halfSize, 0.0f },
                            { 0.0f, 0.0f, halfSize } };
    for (const Vec3d& axis : axes)
    {
        marks.push_back(ColoredVertex{ .Position = position - axis, .Color = color });
        marks.push_back(ColoredVertex{ .Position = position + axis, .Color = color });
    }
}

void AppendProbes(std::vector<ColoredVertex>& marks, const Aabb3d& bounds, float cellSize)
{
    if (cellSize <= 0.0f)
        return;
    const GridTransform3d grid = GridTransform3d::FromBounds(bounds, cellSize);
    if (grid.PointCount() > kMaxDrawnProbes)
        return;
    for (std::uint32_t z = 0; z < grid.DimsZ; ++z)
        for (std::uint32_t y = 0; y < grid.DimsY; ++y)
            for (std::uint32_t x = 0; x < grid.DimsX; ++x)
                AppendCross(marks, grid.PointPosition(x, y, z), cellSize * 0.08f, EditorTheme::IrradianceProbePoint);
}

void AppendMarksOf(std::vector<ColoredVertex>& marks, const Aabb3d& bounds, const IrradianceVolumeComponent& volume)
{
    AppendProbes(marks, bounds, volume.CellSize);
}

void AppendMarksOf(std::vector<ColoredVertex>& marks, const Aabb3d& bounds, const ReflectionVolumeComponent& volume)
{
    AppendCross(marks, bounds.Center() + volume.CaptureOffset, kCaptureCrossHalfSize, EditorTheme::ReflectionVolume);
}

template <typename Volume>
void AppendVolumes(LightingVolumeStrokes& strokes, const EditorScene& scene, std::span<const SelectableRef> selection,
                   const Vec4& color)
{
    const Registry& registry = scene.GetRegistry();
    for (const EntityId entity : scene.GetAllEntities())
    {
        const Volume* volume = registry.Components.TryGetIfRegistered<Volume>(entity);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (volume == nullptr || transform == nullptr || !scene.IsEntityEffectivelyVisible(entity))
            continue;
        const Aabb3d bounds = Aabb3d::FromCenterHalfExtent(transform->Position, volume->HalfExtents);
        AppendBoxEdges(strokes.Boxes, bounds, color, EditorTheme::OverlayLinePixels);

        const bool isSelected = std::ranges::any_of(selection, [&](const SelectableRef& ref) {
            return ref.Registry == registry.Id && ref.Entity == entity;
        });
        if (isSelected)
            AppendMarksOf(strokes.Marks, bounds, *volume);
    }
}
} // namespace

LightingVolumeStrokes StrokesOfLightingVolumes(const EditorScene& scene, std::span<const SelectableRef> selection)
{
    LightingVolumeStrokes strokes;
    AppendVolumes<IrradianceVolumeComponent>(strokes, scene, selection, EditorTheme::IrradianceVolume);
    AppendVolumes<ReflectionVolumeComponent>(strokes, scene, selection, EditorTheme::ReflectionVolume);
    return strokes;
}
