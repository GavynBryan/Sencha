#include "editmodes/PointDrag.h"

#include "handles/GizmoMath.h"
#include "tools/ToolContext.h"
#include "viewport/EditorViewport.h"
#include "viewport/ElementSnap.h"

#include <cmath>
#include <utility>

namespace
{
constexpr float kLeastSlope = 0.02f; // the sine of the ray's angle to the grid
} // namespace

std::optional<Vec3d> SlidePoint(const Vec3d& from, const Ray3d& ray, const GridPlane& grid, PointSlide slide)
{
    const Vec3d normal = grid.AxisV.Cross(grid.AxisU).Normalized();
    if (slide == PointSlide::OffGrid)
    {
        const std::optional<double> along = GizmoMath::ClosestAxisParam(from, normal, ray);
        if (!along)
            return std::nullopt;
        const double offset = grid.SnapEnabled ? GizmoMath::SnapAxisOffset(*along, from.Dot(normal),
                                                                            grid.Origin.Dot(normal), grid.Spacing)
                                               : *along;
        return from + normal * static_cast<float>(offset);
    }
    if (std::abs(ray.Direction.Normalized().Dot(normal)) < kLeastSlope)
        return std::nullopt;
    const std::optional<Vec3d> crossing = GizmoMath::RayPlanePoint(ray, from, normal);
    if (!crossing)
        return std::nullopt;
    GridPlane level = grid;
    level.Origin += normal * (from - grid.Origin).Dot(normal);
    return level.Snap(*crossing);
}

PointDrag::PointDrag(PointEditTarget target, std::unique_ptr<IValueEditTransaction<DraggedPoint>> edit,
                     const PointerEvent& press)
    : Target(std::move(target))
    , Edit(std::move(edit))
    , From(Target.World)
    , Shown{ .Place = Target.World }
{
    Gesture.Press(press);
}

void PointDrag::OnPointerMove(ToolContext& context, EditorViewport& viewport, const PointerEvent& pointer)
{
    (void)Gesture.Move(pointer);
    Held = pointer.Modifiers;
    if (Gesture.IsDragging())
        DragTo(context, viewport, pointer.Position);
}

void PointDrag::DragTo(const ToolContext& context, const EditorViewport& viewport, Vec2d pixel)
{
    const PointSlide slide = Held.Shift ? PointSlide::OffGrid : PointSlide::AcrossGrid;
    if (slide != Slide)
        From = Shown.Place;
    Slide = slide;
    std::optional<Vec3d> place = ElementSnapPoint(context, viewport, pixel);
    if (!place)
        place = SlidePoint(From, viewport.Projection().RayThroughPixel(pixel), viewport.GetGrid(context.Grid), slide);
    Shown = { .Place = place.value_or(Shown.Place), .Alone = Held.Alt };
    Edit->Preview(Shown);
}

void PointDrag::OnPointerUp(ToolContext& context, EditorViewport& viewport, const PointerEvent& pointer)
{
    if (Gesture.IsDragging())
    {
        // A key let go just before the button changes nothing that was seen.
        DragTo(context, viewport, pointer.Position);
        Edit->Commit(Shown);
        return;
    }
    Edit->Cancel();
    if (Gesture.PressPointer().Modifiers.Ctrl && Target.Remove)
        Target.Remove();
}

void PointDrag::OnCancel(ToolContext&)
{
    Edit->Cancel();
}
