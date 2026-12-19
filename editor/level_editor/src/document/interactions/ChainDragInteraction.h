#pragma once

#include "document/placement/PendingPlacement.h"
#include "interaction/IInteraction.h"

// Runs the pending chain from where it was pressed to wherever the pointer points. The release
// makes it as shown; a cancel makes nothing.
class ChainDragInteraction final : public IInteraction
{
public:
    explicit ChainDragInteraction(const PendingPlacement& pressed);

    void OnPointerMove(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    void OnPointerUp(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer) override;
    void OnCancel(ToolContext& ctx) override;

private:
    PendingPlacement Pressed;
};
