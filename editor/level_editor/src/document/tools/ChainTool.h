#pragma once

#include "document/placement/ChainPlan.h"
#include "tools/ITool.h"

#include <optional>
#include <string>
#include <vector>

// Runs a chain of the link prefab in hand: a click hangs it from the pointer, a drag runs it to
// another point. docs/editor/level-design.md, "Chains and ropes".
class ChainTool final : public ITool
{
public:
    [[nodiscard]] std::string_view GetId() const override { return "chain"; }
    [[nodiscard]] std::string_view GetDisplayName() const override { return "Chain"; }
    [[nodiscard]] IconId GetIcon() const override { return IconId::Chain; }
    [[nodiscard]] Shortcut GetShortcut() const override;
    [[nodiscard]] ToolGizmo Gizmo() const override { return ToolGizmo::None; }
    [[nodiscard]] std::span<const ResourceRole> Resources() const override;

    void OnDeactivate(ToolContext& ctx) override;
    void OnCancel(ToolContext& ctx) override;
    void OnResourceChanged(ToolContext& ctx, AssetType type) override;
    InputConsumed OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) override;
    void OnHoverEnd(ToolContext& ctx) override;
    InputConsumed OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    std::unique_ptr<IInteraction> BeginDrag(ToolContext& ctx, EditorViewport& viewport,
                                            const PointerEvent& pressPointer) override;

    [[nodiscard]] std::vector<PropertyNode> Parameters(const ToolContext& ctx) const override;
    PropertyEditResult SetParameter(ToolContext& ctx, std::string_view key, std::string_view value) override;
    [[nodiscard]] std::string Hint(const ToolContext& ctx) const override;

private:
    [[nodiscard]] PropertyEditResult Set(std::string_view key, std::string_view value);
    // Pends a chain straight down from `from`, or why the prefab makes none.
    void Hang(ToolContext& ctx, const ChainEnd& from);
    // The pending chain takes the prefab and the settings there are now, where it stands.
    void Reaim(ToolContext& ctx);

    ChainSettings Settings;
    // The prefab in hand, read when it comes into hand and when aiming starts, never per move.
    std::string Prefab;
    ChainLinkReading Link;
};
