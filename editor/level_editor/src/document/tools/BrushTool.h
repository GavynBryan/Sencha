#pragma once

#include "tools/ITool.h"

#include "BrushCreationSettings.h"

#include "document/interactions/BrushCreationPlane.h"
#include "viewport/ViewportId.h"

#include "selection/SelectableRef.h"

#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>

#include <optional>
#include <span>
#include <vector>

class LevelTarget;

class BrushTool : public ITool
{
public:
    explicit BrushTool(LevelTarget& level);

    // Brush creation lifecycle. Invariants: State == Pending exactly while
    // SetPending's scene entity (PendingEntity) is alive and
    // PendingPreviousSelection holds the selection to restore on cancel.
    // Transitions happen only in SetPending (Idle -> Pending) and
    // CommitPending / CancelPending (Pending -> Idle).
    // Dragging is deliberately not a state here: the live
    // BrushCreateDragInteraction owned by the InteractionHost is that phase,
    // and BeginDrag commits any pending brush first, so while a create-drag
    // runs the tool is Idle.
    enum class BrushToolState : std::uint8_t { Idle, Pending };

    // A drag-authored primitive awaiting commit. Placement is captured once at
    // drag release; from then on the live scene entity owns the transform (so
    // gizmo edits to the pending brush stick) and the generator settings
    // reshape only the local mesh.
    struct PendingBrush
    {
        Vec3d Center{};
        Vec3d HalfExtents{ 0.5f, 0.5f, 0.5f };
        Quatf Rotation = Quatf::Identity();
        int DepthAxis = 1;
        // Side of the drag's rest plane the depth extent grows toward,
        // measured along the brush's local depth axis.
        float DepthSign = 1.0f;
        // The drag's own depth half-extent (zero for a Plane drag).
        float DragDepthHalf = 0.0f;
        // Minimum depth for a solid regenerated from a zero-depth drag;
        // captured from the grid at SetPending, never re-read afterwards.
        float DepthFloorHalf = 0.0f;
        // Depth half the most recent rebuild used. A primitive-class change
        // shifts the entity along its depth axis by the difference so the
        // rest side stays fixed.
        float LastBuiltDepthHalf = 0.0f;
        // Local AABB of the mesh the most recent rebuild generated. When the
        // live mesh's bounds differ, an external edit reshaped the pending
        // brush (bounds handles, face drags); RefreshPending adopts the live
        // bounds into the generation parameters instead of wiping the edit.
        Vec3d LastBuiltBoundsMin{};
        Vec3d LastBuiltBoundsMax{};
        // An Outline brush's corners, fitted to HalfExtents (BrushPrimitiveParams).
        std::vector<Vec2dd> Outline = {};
    };

    std::string_view GetId() const override;
    std::string_view GetDisplayName() const override;
    IconId GetIcon() const override;
    void OnActivate(ToolContext& ctx) override;
    void OnDeactivate(ToolContext& ctx) override;
    void OnCancel(ToolContext& ctx) override;
    void OnResourceChanged(ToolContext& ctx, AssetType type) override;
    InputConsumed OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    InputConsumed OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) override;
    InputConsumed OnKeyDown(ToolContext& ctx, const KeyDownEvent& event) override;
    std::unique_ptr<IInteraction> BeginDrag(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pressPointer) override;

    [[nodiscard]] bool HasPending() const { return State == BrushToolState::Pending; }
    // The Outline corners clicked so far, in world space; empty when none is
    // being drawn.
    [[nodiscard]] std::span<const Vec3d> OutlineCorners() const { return Corners; }

    // Called by the create-drag interaction on release; takes ownership of the
    // preview until commit or cancel.
    void SetPending(ToolContext& ctx, const PendingBrush& pending);

    // Rebuilds the pending preview after a BrushCreationSettings edit.
    void RefreshPending(ToolContext& ctx);

    // True when the active material changed after the pending preview was last
    // built; a RefreshPending restyles the preview with it.
    [[nodiscard]] bool PendingMaterialStale(const ToolContext& ctx) const;

    [[nodiscard]] std::vector<PropertyNode> Parameters(const ToolContext& ctx) const override;
    PropertyEditResult SetParameter(ToolContext& ctx, std::string_view key, std::string_view value) override;
    [[nodiscard]] ToolDraft Draft() const override { return HasPending() ? ToolDraft::Ready : ToolDraft::None; }
    [[nodiscard]] std::string Hint(const ToolContext& ctx) const override;
    [[nodiscard]] Shortcut GetShortcut() const override;

    // The primitives as the tool's variants; Creation.ActivePrimitive is the
    // one in effect for the next drag. The properties row reshapes a pending
    // brush by writing the settings and refreshing; a variant chosen through
    // the registry has already placed it.
    [[nodiscard]] std::span<const Variant> GetVariants() const override;
    [[nodiscard]] int GetActiveVariant(const ToolContext& ctx) const override;
    void SelectVariant(ToolContext& ctx, std::size_t index) override;

    // The primitive the next drag creates and its shape parameters. Owned here
    // because only this tool acts on them; the properties UI drives them and
    // regenerates the pending preview in place.
    BrushCreationSettings Creation;

    // Commits the pending brush as one undoable create and drops the preview.
    // The pending brush is placed work (dragged out at a chosen size), so this
    // is also how a save resolves it, and how a tool switch clicks it off.
    void CommitPending(ToolContext& ctx) override;
    void CancelPending(ToolContext& ctx);

private:
    LevelTarget& Level;
    BrushToolState State = BrushToolState::Idle;
    PendingBrush Pending;
    EntityId PendingEntity = {};
    AssetRef PendingMaterial; // the active material the last rebuild stamped
    std::vector<SelectableRef> PendingPreviousSelection;

    // An Outline being drawn: corners on the plane the first click resolved,
    // in the view it was clicked in.
    std::vector<Vec3d> Corners;
    std::optional<BrushCreationPlane> CornerPlane;
    ViewportId CornerView;
    std::string OutlineRefusal; // why the last close was refused, for the hint

    InputConsumed PlaceCorner(ToolContext& ctx, EditorViewport& viewport, Vec2d pos);
    void ShowOutline(ToolContext& ctx, const std::optional<Vec3d>& cursor);
    void CloseOutline(ToolContext& ctx);
    void ClearOutline(ToolContext& ctx);
};
