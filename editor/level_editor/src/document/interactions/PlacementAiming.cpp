#include "PlacementAiming.h"

#include "document/placement/PlacementRules.h"
#include "document/placement/PlacementResolver.h"
#include "document/placement/PlacementSession.h"
#include "tools/ToolContext.h"

bool AimPlacementAt(ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel, const PlacementSubject& subject,
                    float yaw, PlacementStance stance)
{
    const bool needsSurface = PlacementRulesOf(subject.Key).Pose == PlacementPose::LyingOnSurface;
    const std::optional<PlacementLanding> landing =
        PlacementLandingAt(ctx.Picking, viewport, pixel, ctx.Scene, ctx.Grid,
                           needsSurface ? PlacementStance::OutFromSurface : stance);
    if (!landing.has_value() || (needsSurface && !landing->On.IsValid()))
    {
        ctx.Placement.Withdraw();
        return false;
    }
    ctx.Placement.Aim(subject, landing->Site, yaw, ctx.Document, landing->On);
    return true;
}
