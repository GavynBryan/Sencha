#include "EditorComponentAdapter.h"

#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"
#include "document/commands/SetZoneBoundsCommand.h"
#include "selection/SelectionService.h"
#include "EditorTheme.h"
#include "viewport/EditorViewport.h"

#include <world/serialization/SceneSerializer.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <cmath>
#include "document/DocumentSerialization.h"

namespace
{
// What is drawn over everything in a view is picked by where it is on screen.
std::optional<EntityId> LineUnder(std::span<const EditorPickLine> lines, const PixelProjection& view, Vec2d point,
                                  const EditorScene& scene)
{
    std::optional<EntityId> under;
    float nearest = EditorTheme::LinePickPixels * EditorTheme::LinePickPixels;
    for (const EditorPickLine& line : lines)
    {
        const std::optional<ProjectedSegment> seen = view.SegmentToPixels(line.From, line.To);
        if (!seen || scene.IsEntityEffectivelyLocked(line.Entity))
            continue;
        if (const float away = SqrDistanceToSegment(point, seen->From.Pixel, seen->To.Pixel); away <= nearest)
        {
            nearest = away;
            under = line.Entity;
        }
    }
    return under;
}

std::optional<EntityId> MarkerUnder(std::span<const EditorMarker> markers, const PixelProjection& view, Vec2d point,
                                    const EditorScene& scene)
{
    std::optional<EntityId> under;
    float nearest = EditorTheme::MarkerPixels * 0.5f;
    for (const EditorMarker& marker : markers)
    {
        const std::optional<ProjectedPoint> at = view.WorldToPixel(marker.World);
        if (!at || scene.IsEntityEffectivelyLocked(marker.Entity))
            continue;
        if (const float away = (at->Pixel - point).Magnitude(); away <= nearest)
        {
            nearest = away;
            under = marker.Entity;
        }
    }
    return under;
}


class ZoneBoundsTransaction final : public IValueEditTransaction<Aabb3d>
{
public:
    ZoneBoundsTransaction(WorldDocument& world, CommandStack& commands, ZoneId zone,
                          Aabb3d before, bool beforeOverride)
        : World(world), Commands(commands), Zone(zone), Before(before)
        , BeforeOverride(beforeOverride) {}

    void Preview(const Aabb3d& value) override
    {
        for (ZoneHeader& header : World.Manifest().Zones)
            if (header.Id == Zone)
            {
                header.Bounds = value;
                header.BoundsOverridden = true;
                return;
            }
    }

    void Commit(const Aabb3d& value) override
    {
        Preview(Before);
        for (ZoneHeader& header : World.Manifest().Zones)
            if (header.Id == Zone)
                header.BoundsOverridden = BeforeOverride;
        Commands.Execute(std::make_unique<SetZoneBoundsCommand>(
            World, Zone, Before, BeforeOverride, value, true));
    }

    void Cancel() override
    {
        for (ZoneHeader& header : World.Manifest().Zones)
            if (header.Id == Zone)
            {
                header.Bounds = Before;
                header.BoundsOverridden = BeforeOverride;
                return;
            }
    }

private:
    WorldDocument& World;
    CommandStack& Commands;
    ZoneId Zone;
    Aabb3d Before;
    bool BeforeOverride = false;
};

std::optional<float> IntersectRectangle(const Ray3d& ray,
                                        const EditorPickProxy& proxy)
{
    const Vec3d normal = -proxy.LocalToWorld.Forward();
    const float denominator = ray.Direction.Dot(normal);
    if (std::abs(denominator) <= 1.0e-6f)
        return std::nullopt;
    const float distance = (proxy.LocalToWorld.Position - ray.Origin).Dot(normal)
        / denominator;
    if (distance < 0.0f)
        return std::nullopt;
    const Vec3d delta = ray.PointAt(distance) - proxy.LocalToWorld.Position;
    if (std::abs(delta.Dot(proxy.LocalToWorld.Right())) > proxy.HalfExtents.X
        || std::abs(delta.Dot(proxy.LocalToWorld.Up())) > proxy.HalfExtents.Y)
        return std::nullopt;
    return distance;
}

}

bool EditorComponentAdapterRegistry::Register(
    std::unique_ptr<IEditorComponentAdapter> adapter)
{
    if (adapter == nullptr || Adapters.contains(adapter->Type()))
        return false;
    Adapters.emplace(adapter->Type(), std::move(adapter));
    return true;
}

const IEditorComponentAdapter* EditorComponentAdapterRegistry::Find(
    ComponentTypeId type) const
{
    const auto it = Adapters.find(type);
    return it == Adapters.end() ? nullptr : it->second.get();
}

bool EditorComponentAdapterRegistry::IsPresented(ComponentTypeId type) const
{
    return std::ranges::any_of(Adapters, [&](const auto& entry) {
        const std::vector<ComponentTypeId> presented = entry.second->PresentedComponents();
        return std::ranges::find(presented, type) != presented.end();
    });
}

EditorAffordanceService::EditorAffordanceService(
    WorldDocument& world, SelectionService& selection, CommandStack& commands,
    GridSettings& grid)
    : World(world), Selection(selection), Commands(commands), Grid(grid)
{
}

void EditorComponentAdapterRegistry::ResolveEntries() const
{
    const auto& serializers = EditorSceneSerializers().Entries();
    if (ResolvedSerializerCount == serializers.size() && Resolved.size() == Adapters.size())
        return;

    // Affordance authors first, so the per-entity pass can walk a prefix. Both
    // passes keep serializer-registration order within their half, which is
    // what makes affordance output and diagnostics deterministic.
    Resolved.clear();
    Resolved.reserve(Adapters.size());
    for (const bool viewport : { true, false })
    {
        for (const auto& serializer : serializers)
        {
            const auto it = Adapters.find(serializer->TypeId());
            if (it == Adapters.end()
                || it->second->AuthorsViewportAffordances() != viewport)
            {
                continue;
            }
            Resolved.push_back({ it->second.get(), serializer.get() });
        }
        if (viewport)
            ViewportCount = Resolved.size();
    }
    ResolvedSerializerCount = serializers.size();
}

SelectableRef EditorComponentInspectorContext::Ref() const
{
    return SelectableRef::EntitySelection(Scene.GetRegistry().Id, Entity);
}

void EditorAffordanceService::Build(ViewportAffordanceOutput& output) const
{
    ++Builds;
    EditorDocument& document = World.FocusDocument();
    EditorScene& scene = document.GetScene();
    const ::Registry& registry = scene.GetRegistry();
    const SelectableRef selected = Selection.GetPrimarySelection();

    // Adapters outer, entities inner: only adapters that author affordances can
    // contribute, and there are a handful of those against every registered
    // component type.
    const std::span<const EditorComponentAdapterRegistry::Entry> entries =
        Adapters.ViewportEntries();
    if (!entries.empty())
    {
        for (EntityId entity : scene.GetAllEntities())
        {
            if (!scene.IsEntityEffectivelyVisible(entity))
                continue;
            const Transform3f* transform = scene.TryGetWorldTransform(entity);
            for (const EditorComponentAdapterRegistry::Entry& entry : entries)
            {
                if (!entry.Serializer->HasComponent(entity, registry))
                    continue;
                const bool primary = selected.IsEntity() && selected.Registry == registry.Id && selected.Entity == entity;
                entry.Adapter->BuildViewport(EditorComponentContext{
                    .World = World,
                    .Document = document,
                    .Scene = scene,
                    .Commands = Commands,
                    .Entity = entity,
                    .Transform = transform != nullptr ? *transform : Transform3f::Identity(),
                    .Selected = primary,
                    .PointedField = primary ? std::string_view(PointedField) : std::string_view{},
                }, output);
            }
        }
    }

    if (selected.IsEntity() && scene.IsEntityEffectivelyLocked(selected.Entity))
        output.DropEditTargets();

    std::vector<const IComponentSerializer*> drawn;
    for (const EditorComponentAdapterRegistry::Entry& entry : entries)
        drawn.push_back(entry.Serializer);
    Markers.Collect(scene, drawn, output.Markers);

    AppendZoneBoundsTarget(output);
}

void EditorAffordanceService::AppendZoneBoundsTarget(
    ViewportAffordanceOutput& output) const
{
    if (!World.IsWorld() || !Selection.GetSelection().empty())
        return;
    const ZoneHeader* zone = nullptr;
    const ZoneId selectedZone = World.SelectedZone().IsValid()
        ? World.SelectedZone() : World.FocusZone();
    for (const ZoneHeader& candidate : World.Manifest().Zones)
        if (candidate.Id == selectedZone)
        {
            zone = &candidate;
            break;
        }
    if (zone == nullptr || !zone->Bounds.IsValid())
        return;
    const ZoneId id = zone->Id;
    const Aabb3d bounds = zone->Bounds;
    const bool overridden = zone->BoundsOverridden;
    output.Aabbs.push_back(AabbEditTarget{
        .LocalToWorld = Transform3f::Identity(),
        .Value = bounds,
        .BeginEdit = [this, id, bounds, overridden]
        {
            return std::make_unique<ZoneBoundsTransaction>(
                World, Commands, id, bounds, overridden);
        },
    });
}

std::optional<std::pair<SelectableRef, float>> EditorAffordanceService::Pick(
    const EditorViewport& viewport, Vec2d point, const Ray3d& ray, const EditorScene& scene) const
{
    if (&scene != &World.FocusDocument().GetScene())
        return std::nullopt;
    ViewportAffordanceOutput output;
    Build(output);
    std::optional<std::pair<SelectableRef, float>> best;
    const auto consider = [&](EntityId entity, float distance) {
        if (best && best->second <= distance)
            return;
        best = std::pair{ SelectableRef::EntitySelection(scene.GetRegistry().Id, entity), distance };
    };
    for (const EditorPickProxy& proxy : output.PickProxies)
        if (const std::optional<float> distance = IntersectRectangle(ray, proxy))
            consider(proxy.Entity, *distance);

    // Both are drawn over everything in the view, so they are picked ahead of
    // whatever lies behind: an icon first, as the smaller of the two.
    const PixelProjection projection = viewport.Projection();
    std::optional<EntityId> onTop = MarkerUnder(output.Markers, projection, point, scene);
    if (!onTop)
        onTop = LineUnder(output.PickLines, projection, point, scene);
    if (onTop)
        return std::pair{ SelectableRef::EntitySelection(scene.GetRegistry().Id, *onTop), 0.0f };
    return best;
}

bool EditorAffordanceService::AllowsScaleForSelection() const
{
    const SelectableRef selected = Selection.GetPrimarySelection();
    if (!selected.IsEntity())
        return true;
    const ::Registry& registry = World.FocusDocument().GetRegistry();
    if (selected.Registry != registry.Id)
        return true;
    for (const EditorComponentAdapterRegistry::Entry& entry : Adapters.Entries())
        if (entry.Serializer->HasComponent(selected.Entity, registry)
            && !entry.Adapter->AllowEntityScale())
            return false;
    return true;
}

bool EditorAffordanceService::HasEditTargets() const
{
    ViewportAffordanceOutput output;
    Build(output);
    return output.HasEditTargets();
}
