#include "PlacementAiming.h"

#include "document/placement/PlacementResolver.h"
#include "document/placement/PlacementSession.h"
#include "tools/ToolContext.h"

bool AimPlacementAt(ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel, const PlacementSubject& subject,
                    float yaw, PlacementStance stance)
{
    const std::optional<PlacementLanding> landing =
        PlacementLandingAt(ctx.Picking, viewport, pixel, ctx.Scene, ctx.Grid, stance);
    if (!landing.has_value())
    {
        ctx.Placement.Withdraw();
        return false;
    }
    ctx.Placement.Aim(subject, landing->Site, yaw, ctx.Document);
    return true;
}
