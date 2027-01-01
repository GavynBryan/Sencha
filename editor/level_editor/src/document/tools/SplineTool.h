#pragma once

#include "document/SplineAuthoring.h"
#include "tools/ITool.h"

#include <optional>
#include <string>
#include <vector>

// Draws a spline: each click adds a point to the selected one, or begins one where none is selected; a click on its line
// puts a point there. Every click is one step. docs/editor/level-design.md, "Splines".
class SplineTool final : public ITool
{
public:
    [[nodiscard]] std::string_view GetId() const override { return "spline"; }
    [[nodiscard]] std::string_view GetDisplayName() const override { return "Spline"; }
    [[nodiscard]] IconId GetIcon() const override { return IconId::Spline; }
    [[nodiscard]] Shortcut GetShortcut() const override;
    [[nodiscard]] ToolGizmo Gizmo() const override { return ToolGizmo::ComponentHandles; }

    void OnDeactivate(ToolContext& ctx) override;
    void OnCancel(ToolContext& ctx) override;
    InputConsumed OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) override;
    void OnHoverEnd(ToolContext& ctx) override;
    InputConsumed OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    InputConsumed OnDoubleClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    InputConsumed OnKeyDown(ToolContext& ctx, const KeyDownEvent& event) override;

    [[nodiscard]] std::vector<PropertyNode> Parameters(const ToolContext& ctx) const override;
    PropertyEditResult SetParameter(ToolContext& ctx, std::string_view key, std::string_view value) override;
    [[nodiscard]] std::string Hint(const ToolContext& ctx) const override;

private:
    // The selected spline as a click at a place would leave it.
    struct Drawn
    {
        EntityId Entity;
        SplineForm Before;
        SplineForm After;
        std::size_t Added = 0; // which point is the new one
    };

    [[nodiscard]] std::optional<Vec3d> PlaceUnder(const ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel) const;
    [[nodiscard]] std::optional<Drawn> DrawnAt(const ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel) const;

    bool IsSmooth = true;
    float Height = 0.0f; // metres
};
