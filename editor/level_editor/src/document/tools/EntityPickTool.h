#pragma once

#include "tools/ITool.h"

#include <ecs/EntityId.h>

#include <cstdint>
#include <functional>
#include <string>

// One entity wanted from the views: what it is for, which will do, and who takes it.
struct EntityPick
{
    std::string For;
    std::function<bool(EntityId)> Admits;
    std::function<void(EntityId)> Take;
};

// In hand only while something waits for an entity: the next click that lands on one it admits
// hands it over (docs/editor/level-design.md, "Pointing at an entity").
class EntityPickTool final : public ITool
{
public:
    // Called before the tool is borrowed.
    void WaitFor(EntityPick pick) { Pick = std::move(pick); }

    [[nodiscard]] std::string_view GetId() const override { return "entity_pick"; }
    [[nodiscard]] std::string_view GetDisplayName() const override { return "Pick an Entity"; }
    [[nodiscard]] IconId GetIcon() const override { return IconId::Pointer; }
    [[nodiscard]] bool UsesTransformGizmo() const override { return false; }
    [[nodiscard]] std::string Hint(const ToolContext& ctx) const override;

    void OnActivate(ToolContext& ctx) override;
    void OnDeactivate(ToolContext& ctx) override;
    InputConsumed OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) override;
    InputConsumed OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    InputConsumed OnKeyDown(ToolContext& ctx, const KeyDownEvent& event) override;

private:
    // The entity under the pointer, or the nearest it is placed under that will do.
    [[nodiscard]] EntityId AdmittedAt(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) const;
    // The pick belongs to what was selected when it was asked for.
    [[nodiscard]] bool IsStale(const ToolContext& ctx) const;

    EntityPick Pick;
    std::uint64_t AskedAtSelection = 0;
    std::string Refused;
};
