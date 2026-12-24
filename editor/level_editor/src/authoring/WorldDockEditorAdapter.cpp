#include "WorldDockEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityValueTransaction.h"
#include "authoring/WorldConnectionRows.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "document/commands/ValueCommand.h"
#include "editmodes/AffordanceHandleMath.h"
#include "properties/SettingProperties.h"
#include "selection/SelectionService.h"

#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

namespace
{
struct DockEntityState
{
    WorldDock Dock;
    Transform3f Transform;
};

// What a drag of the dock's edges changes.
struct DockPlane
{
    Vec2d HalfExtents;
    Transform3f Frame;

    bool operator==(const DockPlane&) const = default;
};

DockPlane PlaneFromRectangle(const DockPlane& before, const RectangleEditValue& rectangle)
{
    DockPlane after{ rectangle.HalfExtents, before.Frame };
    AffordanceHandleMath::ShiftRectangleCentre(after.Frame, rectangle.CenterOffset);
    return after;
}

void WritePlane(EditorScene& scene, EntityId entity, const DockPlane& plane)
{
    if (WorldDock* dock = scene.GetRegistry().Components.TryGet<WorldDock>(entity))
        dock->HalfExtents = plane.HalfExtents;
    scene.SetTransform(entity, plane.Frame);
}

class WorldDockEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override
    {
        return ResolveComponentTypeId<WorldDock>();
    }

    bool AllowEntityScale() const override { return false; }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context,
                       ViewportAffordanceOutput& output) const override
    {
        const Registry& registry = context.Scene.GetRegistry();
        const WorldDock* dock = registry.Components.TryGet<WorldDock>(context.Entity);
        if (dock == nullptr)
            return;

        bool invalid = false;
        for (const ContentRiskRecord& record : context.World.ValidationRecords())
            if (record.Kind == ContentRiskSourceKind::Dock
                && record.SourceId == dock->Id.Value
                && record.Severity == ContentRiskSeverity::Error)
                invalid = true;

        const Vec4 line = invalid ? EditorTheme::PreviewUndemanded
            : context.Selected ? EditorTheme::Selection : EditorTheme::TransitionLine;
        const Vec4 fill{ line.X, line.Y, line.Z, context.Selected ? 0.20f : 0.10f };
        const Vec3d origin = context.Transform.Position;
        const Vec3d right = context.Transform.Right();
        const Vec3d up = context.Transform.Up();
        const Vec3d normal = -context.Transform.Forward();
        const Vec3d r = right * dock->HalfExtents.X;
        const Vec3d u = up * dock->HalfExtents.Y;
        const Vec3d plane[4] = { origin - r - u, origin + r - u,
                                 origin + r + u, origin - r + u };
        for (int i = 0; i < 4; ++i)
            AppendLine(output, plane[i], plane[(i + 1) % 4], line, 2.0f);
        AppendQuad(output, plane[0], plane[1], plane[2], plane[3], fill);

        AppendArrow(output, origin - normal * 0.12f, origin - normal * 1.4f,
                    right, line);
        AppendArrow(output, origin + normal * 0.12f, origin + normal * 1.4f,
                    right, line);
        if ((dock->Directions & DockDirectionAToB) != 0)
            AppendArrow(output, origin - normal * 0.65f + right * 0.22f,
                        origin + normal * 0.65f + right * 0.22f, up, line);
        if ((dock->Directions & DockDirectionBToA) != 0)
            AppendArrow(output, origin + normal * 0.65f - right * 0.22f,
                        origin - normal * 0.65f - right * 0.22f, up, line);

        output.Labels.push_back({ origin - normal * 1.55f, line,
            "A: " + ZoneDisplayName(context.World.Manifest(), dock->ZoneA) });
        output.Labels.push_back({ origin + normal * 1.55f, line,
            "B: " + ZoneDisplayName(context.World.Manifest(), dock->ZoneB) });
        if (invalid)
            output.Labels.push_back({ origin + up * (dock->HalfExtents.Y + 0.35f), line,
                                      "Invalid Dock" });

        output.PickProxies.push_back({
            .Shape = EditorPickProxy::Kind::Rectangle,
            .Entity = context.Entity,
            .LocalToWorld = context.Transform,
            .HalfExtents = dock->HalfExtents,
        });
        if (!context.Selected)
            return;
        const DockPlane before{ dock->HalfExtents, context.Transform };
        output.Rectangles.push_back(RectEditTarget{
            .LocalToWorld = context.Transform,
            .HalfExtents = dock->HalfExtents,
            .BeginEdit = [context, before]
            {
                return std::make_unique<EntityValueTransaction<RectangleEditValue, DockPlane>>(
                    context, before, PlaneFromRectangle, WritePlane);
            },
        });
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const Registry& registry = std::as_const(context.Scene.GetRegistry());
        const WorldDock* dock = registry.Components.TryGet<WorldDock>(context.Entity);
        if (dock == nullptr || registry.Components.TryGet<LocalTransform>(context.Entity) == nullptr)
            return {};
        const WorldPartitionManifest& manifest = context.World.Manifest();

        PropertyNode group;
        group.Key = "dock";
        group.Descriptor.Kind = PropertyKind::Group;
        group.Descriptor.Label = "Dock";
        group.Descriptor.Verbs = { { .Id = "swap", .Label = "Swap Sides" },
                                   { .Id = "suggest", .Label = "Suggest Zones From Bounds" } };

        PropertyNode id = NoteProperty("id", "Id", std::format("{:016x}", dock->Id.Value));
        id.Descriptor.Verbs.push_back({ .Id = "generate", .Label = "Generate" });
        group.Children.push_back(std::move(id));
        group.Children.push_back(ZoneChoiceRow("zone_a", "Zone A", manifest, dock->ZoneA));
        group.Children.push_back(ZoneChoiceRow("zone_b", "Zone B", manifest, dock->ZoneB));
        group.Children.push_back(DirectionsRow(dock->Directions));
        const std::array<double, 2> size{ dock->HalfExtents.X * 2.0, dock->HalfExtents.Y * 2.0 };
        group.Children.push_back(VectorProperty("size", "Width, Height", size));

        // Bounds that overlap leave the suggestion ambiguous: the person picks.
        if (SuggestionFor == context.Ref())
        {
            if (!AmbiguousA.empty())
                group.Children.push_back(CandidateChoice("candidate_a", "Side A could be", manifest, AmbiguousA));
            if (!AmbiguousB.empty())
                group.Children.push_back(CandidateChoice("candidate_b", "Side B could be", manifest, AmbiguousB));
            if (!SuggestionStatus.empty())
                group.Children.push_back(NoteProperty("suggestion", "Suggestion", SuggestionStatus));
        }

        AppendValidationNotes(group.Children, context.World.ValidationRecords(), ContentRiskSourceKind::Dock,
                              dock->Id.Value, "Assignments and geometry are valid");
        return { std::move(group) };
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const WorldDock* dock = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldDock>(context.Entity);
        if (dock == nullptr)
            return PropertyEditResult::Gone;
        const WorldPartitionManifest& manifest = context.World.Manifest();
        WorldDock after = *dock;
        if (key == "zone_a" || key == "zone_b" || key == "candidate_a" || key == "candidate_b")
        {
            const std::optional<ZoneId> zone = ZoneDisplayedAs(manifest, value);
            if (!zone.has_value())
                return PropertyEditResult::Refused;
            (key.ends_with("_a") ? after.ZoneA : after.ZoneB) = *zone;
            if (key.starts_with("candidate"))
                (key.ends_with("_a") ? AmbiguousA : AmbiguousB).clear();
        }
        else if (key == "directions")
        {
            const std::optional<std::uint32_t> directions = ParseDirections(value);
            if (!directions.has_value())
                return PropertyEditResult::Refused;
            after.Directions = *directions;
        }
        else if (key == "size")
        {
            const std::optional<std::vector<double>> size = ParseVector(value, 2);
            if (!size.has_value())
                return PropertyEditResult::Refused;
            after.HalfExtents = { std::max(0.025f, static_cast<float>((*size)[0]) * 0.5f),
                                  std::max(0.025f, static_cast<float>((*size)[1]) * 0.5f) };
        }
        else
        {
            return PropertyEditResult::Gone;
        }
        ApplyDock(context, *dock, after);
        return PropertyEditResult::Applied;
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        Registry& registry = context.Scene.GetRegistry();
        const WorldDock* dock = std::as_const(registry).Components.TryGet<WorldDock>(context.Entity);
        const LocalTransform* local = std::as_const(registry).Components.TryGet<LocalTransform>(context.Entity);
        if (dock == nullptr || local == nullptr)
            return PropertyEditResult::Gone;
        if (key == "id" && verb == "generate")
        {
            WorldDock after = *dock;
            after.Id = context.World.MintDockId();
            ApplyDock(context, *dock, after);
            return PropertyEditResult::Applied;
        }
        if (key == "dock" && verb == "swap")
        {
            const DockEntityState before{ *dock, local->Value };
            DockEntityState after = before;
            SwapWorldDockSides(after.Dock, after.Transform);
            context.Commands.Execute(std::make_unique<ValueCommand<DockEntityState>>(
                before, after,
                [&scene = context.Scene, &world = context.World, entity = context.Entity](const DockEntityState& value)
                {
                    scene.SetComponent(entity, value.Dock);
                    scene.SetTransform(entity, value.Transform);
                    world.Revalidate();
                },
                context.Document));
            return PropertyEditResult::Applied;
        }
        if (key == "dock" && verb == "suggest")
        {
            Suggest(context, *dock, local->Value);
            return PropertyEditResult::Applied;
        }
        return PropertyEditResult::Gone;
    }

    void PrepareAdded(const EditorComponentInspectorContext& context, std::span<std::byte> added) const override
    {
        EditAddedAs<WorldDock>(added, [&](WorldDock& dock) { dock.Id = context.World.MintDockId(); });
    }

private:
    static PropertyNode CandidateChoice(std::string key, std::string label, const WorldPartitionManifest& manifest,
                                        const std::vector<ZoneId>& candidates)
    {
        PropertyNode node;
        node.Key = std::move(key);
        node.Descriptor.Kind = PropertyKind::Choice;
        node.Descriptor.Label = std::move(label);
        node.Descriptor.Choices.push_back("Choose a zone");
        for (const ZoneId candidate : candidates)
            node.Descriptor.Choices.push_back(ZoneDisplayName(manifest, candidate));
        node.Value = node.Descriptor.Choices.front();
        return node;
    }

    static void ApplyDock(EditorComponentInspectorContext& context, const WorldDock& before, const WorldDock& after)
    {
        context.Commands.Execute(std::make_unique<ValueCommand<WorldDock>>(
            before, after,
            [&scene = context.Scene, &world = context.World, entity = context.Entity](const WorldDock& value)
            {
                scene.SetComponent(entity, value);
                world.Revalidate();
            },
            context.Document));
    }

    void Suggest(EditorComponentInspectorContext& context, const WorldDock& dock, const Transform3f& transform) const
    {
        const Vec3d normal = -transform.Forward();
        const WorldPartitionManifest& manifest = context.World.Manifest();
        WorldDock after = dock;
        const std::vector<ZoneId> sideA = WorldDockZoneCandidates(manifest, transform.Position - normal);
        if (sideA.size() == 1)
            after.ZoneA = sideA.front();
        const std::vector<ZoneId> sideB = WorldDockZoneCandidates(manifest, transform.Position + normal, after.ZoneA);
        if (sideB.size() == 1)
            after.ZoneB = sideB.front();
        if (after.ZoneA != dock.ZoneA || after.ZoneB != dock.ZoneB)
            ApplyDock(context, dock, after);

        SuggestionFor = context.Ref();
        AmbiguousA = sideA.size() > 1 ? sideA : std::vector<ZoneId>{};
        AmbiguousB = sideB.size() > 1 ? sideB : std::vector<ZoneId>{};
        SuggestionStatus.clear();
        if (sideA.empty())
            SuggestionStatus += "No Side A candidate. ";
        if (sideB.empty())
            SuggestionStatus += "No Side B candidate.";
    }

    mutable SelectableRef SuggestionFor;
    mutable std::vector<ZoneId> AmbiguousA;
    mutable std::vector<ZoneId> AmbiguousB;
    mutable std::string SuggestionStatus;
};
}

std::unique_ptr<IEditorComponentAdapter> MakeWorldDockEditorAdapter()
{
    return std::make_unique<WorldDockEditorAdapter>();
}
