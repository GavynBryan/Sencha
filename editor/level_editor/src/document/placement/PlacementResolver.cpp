#include "PlacementResolver.h"

#include "document/EditorScene.h"
#include "document/JointAuthoring.h"
#include "viewport/GridSettings.h"
#include "viewport/ViewportOrientation.h"

#include <physics/components/Collider.h>

namespace
{
// Snapping can take a point off a slope, so it is moved back, straight along the grid plane's normal.
Vec3d SnappedAcrossSurface(const SurfaceHit& surface, const GridSettings& grid)
{
    const GridPlane plane = GridForAxis(surface.Normal);
    const Vec3d snapped = GridThrough(plane, surface.Point, grid).Snap(surface.Point);
    const Vec3d planeNormal = plane.AxisU.Cross(plane.AxisV);
    const float distance = (surface.Point - snapped).Dot(surface.Normal) / planeNormal.Dot(surface.Normal);
    return snapped + planeNormal * distance;
}

PlacementSite SiteStandingOn(const SurfaceHit& surface, Vec3d point, PlacementStance stance)
{
    return stance == PlacementStance::Upright ? UprightSite(point) : SiteOnSurface(point, surface.Normal);
}

bool HasRoundCollider(const EditorScene& scene, EntityId entity)
{
    const Collider* collider = scene.GetRegistry().Components.TryGetIfRegistered<Collider>(entity);
    return collider != nullptr && collider->Shape.Type != CollisionShapeType::Box;
}

// A step to the side would leave a round body, whose normal holds only at the point that was hit.
bool SnapsToGrid(const EditorScene& scene, EntityId body)
{
    return !IsDynamicBody(scene, body) && !HasRoundCollider(scene, body);
}
} // namespace

std::optional<PlacementSite> SiteOnBrushOrGrid(const std::optional<SurfaceHit>& surface,
                                               const std::optional<Vec3d>& gridPoint, const GridSettings& grid,
                                               PlacementStance stance)
{
    if (surface.has_value())
        return SiteStandingOn(*surface, SnappedAcrossSurface(*surface, grid), stance);
    if (gridPoint.has_value())
        return UprightSite(*gridPoint);
    return std::nullopt;
}

std::optional<PlacementLanding> PlacementLandingAt(const PickingService& picking, const EditorViewport& viewport,
                                                   Vec2d pixel, const EditorScene& scene, const GridSettings& grid,
                                                   PlacementStance stance)
{
    const std::optional<SurfaceHit> surface = picking.PickSurface(viewport, pixel, scene);
    const std::optional<BodyHit> body = picking.PickBody(viewport, pixel, scene);
    if (body && (!surface || body->Distance < surface->Distance))
    {
        const SurfaceHit struck{ .Point = body->Point, .Normal = body->Normal, .Entity = body->Entity,
                                 .Distance = body->Distance };
        const Vec3d point = SnapsToGrid(scene, body->Entity) ? SnappedAcrossSurface(struck, grid) : struck.Point;
        return PlacementLanding{ .Site = SiteStandingOn(struck, point, stance), .On = body->Entity };
    }
    const std::optional<PlacementSite> site =
        SiteOnBrushOrGrid(surface, picking.ProjectPointToGrid(viewport, pixel, grid), grid, stance);
    if (!site)
        return std::nullopt;
    return PlacementLanding{ .Site = *site, .On = surface ? surface->Entity : EntityId{} };
}
