#include "ChainDragInteraction.h"

#include "document/placement/PlacementCommand.h"
#include "document/placement/PlacementResolver.h"
#include "document/placement/PlacementSession.h"
#include "tools/ToolContext.h"

ChainDragInteraction::ChainDragInteraction(const PendingPlacement& pressed)
    : Pressed(pressed)
{
}

void ChainDragInteraction::OnPointerMove(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    // Off everything, the chain stays where it last reached.
    if (const std::optional<PlacementLanding> landing =
            PlacementLandingAt(ctx.Picking, viewport, pointer.Position, ctx.Scene, ctx.Grid, PlacementStance::Upright))
        ctx.Placement.Aim(PendingChain(Pressed.Subject,
                                       PlanChain(Pressed.Chain->Link, Pressed.Chain->Settings, Pressed.Chain->From,
                                                 ReadChainEnd(ctx.Document, *landing))));
}

void ChainDragInteraction::OnPointerUp(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    (void)PlacePending(ctx.Placement, ctx.Document, ctx.Selection, ctx.Commands);
}

void ChainDragInteraction::OnCancel(ToolContext& ctx)
{
    ctx.Placement.Clear();
}
