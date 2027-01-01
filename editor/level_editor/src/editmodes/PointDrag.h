#pragma once

#include "authoring/EditorComponentAdapter.h"
#include "input/GestureRecognizer.h"
#include "interaction/IInteraction.h"

#include <math/geometry/3d/Ray3d.h>
#include <math/spatial/GridPlane.h>

#include <cstdint>
#include <memory>
#include <optional>

enum class PointSlide : std::uint8_t
{
    AcrossGrid, // over the grid's plane, at the height the point has
    OffGrid,    // along the grid's normal
};

// Where the point at `from` is dragged to by `ray`, on the grid's lattice when it snaps. None where the ray runs too nearly
// along the way the point slides to say.
[[nodiscard]] std::optional<Vec3d> SlidePoint(const Vec3d& from, const Ray3d& ray, const GridPlane& grid, PointSlide slide);

// A drag of one point: over the view's grid, or off it with Shift; Alt leaves what would come along. One that never
// leaves its press is a click, which removes the point with Ctrl.
class PointDrag final : public IInteraction
{
public:
    PointDrag(PointEditTarget target, std::unique_ptr<IValueEditTransaction<DraggedPoint>> edit, const PointerEvent& press);

    void OnPointerMove(ToolContext& context, EditorViewport& viewport, const PointerEvent& pointer) override;
    void OnPointerUp(ToolContext& context, EditorViewport& viewport, const PointerEvent& pointer) override;
    void OnCancel(ToolContext& context) override;

private:
    void DragTo(const ToolContext& context, const EditorViewport& viewport, Vec2d pixel);

    PointEditTarget Target;
    std::unique_ptr<IValueEditTransaction<DraggedPoint>> Edit;
    GestureRecognizer Gesture;
    ModifierFlags Held; // as the last move had them
    PointSlide Slide = PointSlide::AcrossGrid;
    Vec3d From; // where this slide began
    DraggedPoint Shown;
};
