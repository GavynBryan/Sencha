#include "PlaceCarryInteraction.h"

#include "document/interactions/PlacementAiming.h"
#include "document/placement/PlacementCommand.h"
#include "document/placement/PlacementSession.h"
#include "tools/ToolContext.h"

#include <utility>

PlaceCarryInteraction::PlaceCarryInteraction(PlacementSubject subject, float yaw, PlacementStance stance)
    : Subject(std::move(subject))
    , Yaw(yaw)
    , Stance(stance)
{
}

void PlaceCarryInteraction::OnPointerMove(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    (void)AimPlacementAt(ctx, viewport, pointer.Position, Subject, Yaw, Stance);
}

void PlaceCarryInteraction::OnPointerUp(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    (void)PlacePending(ctx.Placement, ctx.Document, ctx.Selection, ctx.Commands);
}

void PlaceCarryInteraction::OnCancel(ToolContext& ctx)
{
    ctx.Placement.Clear();
}

void PlaceCarryInteraction::OnPointerLeftViews(ToolContext& ctx)
{
    ctx.Placement.Withdraw();
}
