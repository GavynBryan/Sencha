#pragma once

#include "tools/ITool.h"
#include "brush/BrushMesh.h"

#include <ecs/EntityId.h>

// Click-to-cut edge tool. Its own mode: hovering a brush edge shows a live preview
// of the cut at the cursor's position along the edge (PreviewMesh on the live
// scene), a click commits it (CommitMesh, undoable), and a hotkey/toolbar toggle
// picks loop vs single. Works on any edge under the cursor.
class EdgeCutTool : public ITool
{
public:
    std::string_view GetId() const override;
    std::string_view GetDisplayName() const override;
    IconId GetIcon() const override;

    InputConsumed OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) override;
    void OnHoverEnd(ToolContext& ctx) override;
    InputConsumed OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    InputConsumed OnKeyDown(ToolContext& ctx, const KeyDownEvent& event) override;
    void OnDeactivate(ToolContext& ctx) override;
    void OnCancel(ToolContext& ctx) override;
    // The cut preview follows the cursor; it is a hover artifact, not placed
    // work, so a save drops it rather than cutting the mesh on the user's behalf.
    void CommitPending(ToolContext& ctx) override;

    [[nodiscard]] std::vector<PropertyNode> Parameters(const ToolContext& ctx) const override;
    PropertyEditResult SetParameter(ToolContext& ctx, std::string_view key, std::string_view value) override;
    [[nodiscard]] std::string Hint(const ToolContext& ctx) const override;
    [[nodiscard]] Shortcut GetShortcut() const override;
    [[nodiscard]] ToolGizmo Gizmo() const override { return ToolGizmo::None; }

    // Whole edge ring versus the single edge under the cursor. Tab toggles it,
    // and the toolbar and properties panel both drive it.
    bool LoopCut = true;

private:
    // Revert any active preview, pick the edge under the cursor, and preview its cut.
    void UpdatePreview(ToolContext& ctx, EditorViewport& viewport, Vec2d pos);
    void Commit(ToolContext& ctx);
    void Revert(ToolContext& ctx);

    EntityId PreviewEntity = {}; // the brush currently showing a preview, if any
    BrushMesh Original;          // its pre-cut mesh (to revert and as the commit's "before")
    BrushMesh Pending;           // the cut to commit
    bool PendingValid = false;
};
