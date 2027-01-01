#pragma once

#include "IManipulator.h"
#include "TransformModeMemory.h"
#include "TransformSpace.h"

#include "input/InputEvent.h"
#include "tools/ITool.h"
#include "viewport/ViewportId.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

struct ToolContext;
struct EditorViewport;
class SelectionService;
class MeshEditService;
class EditorAffordanceService;
struct ManipulationSink;
struct GridSettings;

// Generic edit session: owns the ordered manipulator list and routes a
// pointer-down to the first applicable manipulator that gets a hit, beginning its
// drag. Holds no scene knowledge — it reads selection/mode and previews/commits
// only through the injected SelectionService, MeshEditService, and
// ManipulationSink. Replaces the brush-coupled MeshEditSession. Adding a
// manipulator is a push_back here; nothing else changes. (08-select-tool-v2.md)
class ManipulatorSession
{
public:
    ManipulatorSession(SelectionService& selection, MeshEditService& service, ManipulationSink& sink,
                       GridSettings& grid, PivotState& pivot,
                       EditorAffordanceService& affordances);

    // Rebinds to the sink of the newly edited document. The gizmo mode, space,
    // and per-context memory are editor-wide preferences, so they survive; only
    // this one document-bound dependency changes.
    void SetSink(ManipulationSink& sink) { Sink = &sink; }

    InputConsumed OnPointerDown(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer);

    // Tracks the gizmo part under the cursor from a pointer move in `viewport`
    // (true screen coordinates). Hover must come from the input path: the
    // offscreen render pass rebases viewport rects onto its render target, so
    // hit-testing the live mouse there compares mismatched spaces and never
    // hits. ClearHover drops the highlight when the cursor leaves the
    // viewports or a drag owns the pointer.
    // True when a part of it is.
    bool UpdateHover(const EditorViewport& viewport, Vec2d pos);
    void ClearHover();

    // Visuals for every applicable manipulator (drawn by the overlay renderer).
    void BuildVisuals(const EditorViewport& viewport, ManipulatorVisual& out) const;

    // The active transform gizmo. Only manipulators whose Mode() matches it are
    // drawn and hit-tested, so switching modes swaps the visible gizmo.
    [[nodiscard]] TransformMode GetTransformMode() const { return ActiveMode; }
    void SetTransformMode(TransformMode mode);

    // The mode actually drawn/routed. Resize only applies to whole brushes, so in a
    // vertex/edge/face mode, or when the selection has nothing bounds-resizable, it
    // falls back to Move (there is always a working gizmo) without discarding the
    // user's chosen mode. UI highlights this, not ActiveMode.
    [[nodiscard]] TransformMode EffectiveMode() const;
    // Whether the points and sides a component offers can be dragged now.
    [[nodiscard]] bool OffersComponentHandles() const;

    // Called when the element kind changes: restores the gizmo last used in the
    // entered context (object vs element), so leaving Face mode does not carry the
    // element gizmo onto whole-object work and vice versa.
    void OnElementKindChanged(MeshElementKind next);

    // True when the current selection can be bounds-resized (it resolves to at
    // least one brush). Set by the workspace, which owns scene access; unset, the
    // Resize fallback only considers the element kind.
    void SetResizableQuery(std::function<bool()> query) { ResizableQuery = std::move(query); }
    void SetScaleAllowedQuery(std::function<bool()> query)
    { ScaleAllowedQuery = std::move(query); }
    // What the tool in hand leaves to drag (ITool::Gizmo); unset, the transform gizmo. Gates routing,
    // hover and visuals alike, so the gizmo is wholly absent rather than drawn-but-inert or
    // inert-but-drawn.
    void SetGizmoQuery(std::function<ToolGizmo()> query) { GizmoQuery = std::move(query); }

    // True once the pivot has been moved off the computed center (so "set origin to
    // pivot" has something to do).
    [[nodiscard]] bool HasPivotOverride() const { return Pivot.Override.has_value(); }

    // Pivot edit: the Move gizmo moves the transient pivot instead of the selection,
    // so enabling it switches to the Move gizmo (the only one that drives the pivot).
    [[nodiscard]] bool IsEditingPivot() const { return Pivot.Editing; }
    void SetEditingPivot(bool editing)
    {
        Pivot.Editing = editing;
        if (editing)
        {
            GridOriginEditing = false; // the Move gizmo has one target at a time
            ActiveMode = TransformMode::Move;
        }
    }

    // Grid-origin edit: the Move gizmo drags the workspace grid origin (the grid
    // analog of pivot editing). Works with or without a selection.
    [[nodiscard]] bool IsEditingGridOrigin() const { return GridOriginEditing; }
    void SetEditingGridOrigin(bool editing)
    {
        GridOriginEditing = editing;
        if (editing)
        {
            Pivot.Editing = false;
            ActiveMode = TransformMode::Move;
        }
    }

    // The frame the gizmos draw and drag along (see TransformSpace).
    [[nodiscard]] TransformSpace GetTransformSpace() const { return Space; }
    void SetTransformSpace(TransformSpace space) { Space = space; }
    TransformSpace CycleTransformSpace()
    {
        Space = NextTransformSpace(Space);
        return Space;
    }

private:
    [[nodiscard]] ToolGizmo Gizmo() const { return GizmoQuery ? GizmoQuery() : ToolGizmo::Transform; }
    // Whether the tool, the mode and the selection let this one be drawn and dragged.
    [[nodiscard]] bool IsOffered(const IManipulator& manipulator, const ManipulatorContext& context,
                                 const EditorViewport& viewport) const;

    // The gizmo axes for the active TransformSpace (world axes for World, the
    // grid frame for Grid, the primary entity's rotated axes for Local; both
    // fall back to world when they cannot resolve).
    [[nodiscard]] std::array<Vec3d, 3> GizmoAxes() const;
    [[nodiscard]] ManipulatorContext MakeContext(const SelectionSnapshot& snapshot) const;

    SelectionService& Selection;
    MeshEditService& Service;
    // Pointer, not reference: the sink is the one dependency bound to the edited
    // document, so a document swap rebinds it through SetSink while the session
    // (and the gizmo mode, space, and memory it holds) stays put.
    ManipulationSink* Sink;
    GridSettings& Grid;
    PivotState& Pivot;
    EditorAffordanceService& Affordances;
    std::vector<std::unique_ptr<IManipulator>> Manipulators;
    std::function<bool()> ResizableQuery;
    std::function<bool()> ScaleAllowedQuery;
    std::function<ToolGizmo()> GizmoQuery;
    TransformModeMemory Memory;
    TransformSpace Space = TransformSpace::Grid;
    bool GridOriginEditing = false;
    // Selecting a brush shows the resize-bounds gizmo by default (it now works in
    // perspective too); Move/Rotate/Scale are a key or button away.
    TransformMode ActiveMode = TransformMode::Resize;
    // Hovered gizmo part, updated by UpdateHover on the input path and read by
    // BuildVisuals (which cannot derive it; see UpdateHover).
    ViewportId HoverViewport = {};
    int HoverIndex = -1;
    int HoverPart = 0;
};
