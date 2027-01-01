#include "document/tools/SplineTool.h"

#include "EditorTheme.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityChangeSet.h"
#include "document/commands/BuildEntitiesCommand.h"
#include "document/commands/ValueCommand.h"
#include "document/placement/PlacementResolver.h"
#include "overlay/EditorOverlayState.h"
#include "properties/SettingProperties.h"
#include "selection/SelectionService.h"
#include "tools/ToolContext.h"
#include "viewport/EditorViewport.h"

#include <math/geometry/Segment.h>
#include <spline/Spline.h>

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <format>
#include <memory>
#include <utility>

namespace
{
constexpr double kHighest = 1000.0; // metres

struct PlaceOnSpline
{
    std::size_t Stretch = 0;
    float T = 0.0f;
};

// Where its line is under the pointer; none when it is not.
std::optional<PlaceOnSpline> PlaceUnderPointer(const SplineForm& spline, const Transform3f& toWorld,
                                               const PixelProjection& view, Vec2d pixel)
{
    std::optional<PlaceOnSpline> under;
    float nearest = EditorTheme::LinePickPixels * EditorTheme::LinePickPixels;
    for (std::size_t stretch = 0; stretch < SplineStretchCount(spline); ++stretch)
    {
        const auto places = SplineStretchLines(SplineStretchAt(spline, stretch));
        for (std::size_t i = 1; i < places.size(); ++i)
        {
            const std::optional<ProjectedSegment> seen =
                view.SegmentToPixels(toWorld.TransformPoint(places[i - 1]), toWorld.TransformPoint(places[i]));
            if (!seen)
                continue;
            if (const float away = SqrDistanceToSegment(pixel, seen->From.Pixel, seen->To.Pixel); away < nearest)
            {
                nearest = away;
                const float within = seen->ShareAt(SegmentClosestT(pixel, seen->From.Pixel, seen->To.Pixel));
                under = { stretch, (static_cast<float>(i - 1) + within) / static_cast<float>(kLinesPerStretch) };
            }
        }
    }
    return under;
}

// The selected entity, when it is one with a spline that can be edited.
EntityId SelectedSpline(const ToolContext& ctx)
{
    const SelectableRef selected = ctx.Selection.GetPrimarySelection();
    const ::Registry& registry = ctx.Scene.GetRegistry();
    const bool holds = selected.IsEntity() && selected.Registry == registry.Id
                    && SplineFormOf(registry.Components, selected.Entity).has_value()
                    && ctx.Scene.IsEntityEffectivelyVisible(selected.Entity)
                    && !ctx.Scene.IsEntityEffectivelyLocked(selected.Entity);
    return holds ? selected.Entity : EntityId{};
}

std::unique_ptr<ICommand> BeginSplineCommand(const Vec3d& place, ToolContext& ctx)
{
    return std::make_unique<BuildEntitiesCommand>(
        [place](EditorDocument& into, EntityChangeRecorder& recorder) -> std::vector<EntityId> {
            EditorScene& scene = into.GetScene();
            const EntityId entity = scene.CreateEntity(Transform3f::Translation(place), "Spline");
            WriteSplineForm(scene, entity, { .Knots = { SplineKnot{} } });
            recorder.Created(entity);
            return { entity };
        },
        ctx.Document, ctx.Selection);
}

void ChangeSpline(ToolContext& ctx, EntityId entity, SplineForm before, SplineForm after)
{
    if (after != before && IsWithinReach(after))
        ctx.Commands.Execute(MakeEntityValueCommand(entity, std::move(before), std::move(after), WriteSplineForm, ctx.Document));
}

void ClearMarks(ToolContext& ctx)
{
    ctx.Overlay.Segments.clear();
    ctx.Overlay.PointHandles.clear();
}

void MarkPoint(ToolContext& ctx, const Vec3d& place)
{
    ctx.Overlay.PointHandles.push_back({ .World = place, .Fill = EditorTheme::CreatePreview, .Border = EditorTheme::Handle });
}

void MarkStretch(ToolContext& ctx, const SplineForm& spline, std::size_t stretch, const Transform3f& toWorld)
{
    const auto places = SplineStretchLines(SplineStretchAt(spline, stretch));
    for (std::size_t i = 1; i < places.size(); ++i)
        ctx.Overlay.Segments.push_back({ .From = toWorld.TransformPoint(places[i - 1]),
                                         .To = toWorld.TransformPoint(places[i]),
                                         .Color = EditorTheme::CreatePreview,
                                         .Thickness = 2.0f });
}
} // namespace

ITool::Shortcut SplineTool::GetShortcut() const { return { SDLK_L, {} }; }

void SplineTool::OnDeactivate(ToolContext& ctx) { ClearMarks(ctx); }

void SplineTool::OnCancel(ToolContext& ctx) { ClearMarks(ctx); }

void SplineTool::OnHoverEnd(ToolContext& ctx) { ClearMarks(ctx); }

std::optional<Vec3d> SplineTool::PlaceUnder(const ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel) const
{
    const std::optional<PlacementLanding> landing =
        PlacementLandingAt(ctx.Picking, viewport, pixel, ctx.Scene, ctx.Grid, PlacementStance::Upright);
    return landing ? std::optional(landing->Site.Point + Vec3d::Up() * Height) : std::nullopt;
}

std::optional<SplineTool::Drawn> SplineTool::DrawnAt(const ToolContext& ctx, const EditorViewport& viewport,
                                                     Vec2d pixel) const
{
    const EntityId entity = SelectedSpline(ctx);
    const Transform3f* toWorld = entity.IsValid() ? ctx.Scene.TryGetWorldTransform(entity) : nullptr;
    if (toWorld == nullptr)
        return std::nullopt;
    const SplineForm spline = *SplineFormOf(ctx.Scene.GetRegistry().Components, entity);
    if (const std::optional<PlaceOnSpline> on = PlaceUnderPointer(spline, *toWorld, viewport.Projection(), pixel))
        return Drawn{ entity, spline, WithPointWithin(spline, on->Stretch, on->T), on->Stretch + 1 };
    const std::optional<Vec3d> place = PlaceUnder(ctx, viewport, pixel);
    if (!place)
        return std::nullopt;
    return Drawn{ entity, spline, WithPointAdded(spline, toWorld->InverseTransformPoint(*place), IsSmooth), spline.Knots.size() };
}

InputConsumed SplineTool::OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    ClearMarks(ctx);
    if (const std::optional<Drawn> drawn = DrawnAt(ctx, viewport, pos))
    {
        const Transform3f& toWorld = *ctx.Scene.TryGetWorldTransform(drawn->Entity);
        // One more point changes the stretch on either side of it, and of the one it bends.
        const std::size_t first = drawn->Added - std::min<std::size_t>(drawn->Added, 2);
        for (std::size_t stretch = first; stretch < SplineStretchCount(drawn->After) && stretch <= drawn->Added; ++stretch)
            MarkStretch(ctx, drawn->After, stretch, toWorld);
        MarkPoint(ctx, toWorld.TransformPoint(drawn->After.Knots[drawn->Added].Position));
        return InputConsumed::Yes;
    }
    const std::optional<Vec3d> place = PlaceUnder(ctx, viewport, pos);
    if (!place)
        return InputConsumed::No;
    MarkPoint(ctx, *place);
    return InputConsumed::Yes;
}

InputConsumed SplineTool::OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    ClearMarks(ctx);
    if (std::optional<Drawn> drawn = DrawnAt(ctx, viewport, pointer.Position))
        ChangeSpline(ctx, drawn->Entity, std::move(drawn->Before), std::move(drawn->After));
    else if (const std::optional<Vec3d> place = PlaceUnder(ctx, viewport, pointer.Position);
             place && !SelectedSpline(ctx).IsValid())
        ctx.Commands.Execute(BeginSplineCommand(*place, ctx));
    return InputConsumed::Yes;
}

// Two points soon and near one another are two points.
InputConsumed SplineTool::OnDoubleClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    return OnClick(ctx, viewport, pointer);
}

InputConsumed SplineTool::OnKeyDown(ToolContext& ctx, const KeyDownEvent& event)
{
    const EntityId entity = SelectedSpline(ctx);
    // A drag holds the spline as it was when it began, so nothing else may change it until that ends.
    if (!entity.IsValid() || ctx.Commands.HasPendingEdit())
        return InputConsumed::No;
    if (event.Key == SDLK_RETURN)
    {
        ClearMarks(ctx);
        ctx.Selection.ClearSelection();
        return InputConsumed::Yes;
    }
    SplineForm spline = *SplineFormOf(ctx.Scene.GetRegistry().Components, entity);
    if (event.Key != SDLK_BACKSPACE || spline.Knots.empty())
        return InputConsumed::No;
    ClearMarks(ctx);
    SplineForm shorter = WithoutPoint(spline, spline.Knots.size() - 1);
    ChangeSpline(ctx, entity, std::move(spline), std::move(shorter));
    return InputConsumed::Yes;
}

std::vector<PropertyNode> SplineTool::Parameters(const ToolContext& ctx) const
{
    std::vector<PropertyNode> rows{
        ToggleProperty("smooth", "Smooth", IsSmooth, "Bends the curve through each point. Off, it runs straight to the next."),
        NumberProperty("height", "Height", Height, 0.0, kHighest, 0.25, "Metres above what is clicked."),
    };
    if (const EntityId entity = SelectedSpline(ctx); entity.IsValid())
        rows.push_back(ToggleProperty("closed", "Closed", SplineFormOf(ctx.Scene.GetRegistry().Components, entity)->Closed,
                                      "Runs on from the last point back to the first."));
    return rows;
}

PropertyEditResult SplineTool::SetParameter(ToolContext& ctx, std::string_view key, std::string_view value)
{
    if (key == "height")
    {
        const std::optional<double> height = ParseNumber(value, 0.0, kHighest);
        Height = height ? static_cast<float>(*height) : Height;
        return height ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    }
    const std::optional<bool> on = ParseToggle(value);
    if (key == "smooth")
    {
        IsSmooth = on.value_or(IsSmooth);
        return on ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    }
    const EntityId entity = SelectedSpline(ctx);
    if (key != "closed" || !entity.IsValid())
        return PropertyEditResult::Gone;
    if (!on)
        return PropertyEditResult::Refused;
    SplineForm spline = *SplineFormOf(ctx.Scene.GetRegistry().Components, entity);
    SplineForm changed = spline;
    changed.Closed = *on;
    ChangeSpline(ctx, entity, std::move(spline), std::move(changed));
    return PropertyEditResult::Applied;
}

std::string SplineTool::Hint(const ToolContext& ctx) const
{
    const EntityId entity = SelectedSpline(ctx);
    if (!entity.IsValid())
        return "Click to begin a spline";
    const CubicSpline* curve = SplineCurveOf(ctx.Scene.GetRegistry().Components, entity);
    return std::format("{:.2f} m. Click to add a point, or on the line to put one there. Drag points and handles; "
                       "Shift moves off the grid, Alt bends one side, Ctrl and a click removes. Enter begins another",
                       curve->Length());
}
