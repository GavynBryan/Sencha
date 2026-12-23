#include "PlacementResolver.h"

#include "document/EditorScene.h"
#include "document/JointAuthoring.h"
#include "viewport/GridSettings.h"
#include "viewport/ViewportOrientation.h"

#include <physics/PhysicsQueries.h>
#include <physics/components/Collider.h>

#include <cmath>

namespace
{
// Whether what was hit is still there at a point of its plane, which goes on past its edges.
bool ReachesTo(const EditorScene& scene, const SurfaceHit& surface, Vec3d point)
{
    constexpr float kReach = 0.01f;
    const Vec3d outside = point + surface.Normal * kReach;
    if (scene.HasBrushBody(surface.Entity))
        return CastRayAgainstBrushes(scene, Ray3d(outside, -surface.Normal), 2.0f * kReach, true).has_value();
    const Collider* collider = scene.GetRegistry().Components.TryGetIfRegistered<Collider>(surface.Entity);
    const Transform3f* pose = scene.TryGetWorldTransform(surface.Entity);
    return collider != nullptr && pose != nullptr
        && RaycastShapeSurface(collider->Shape, *pose, outside, -surface.Normal, 2.0f * kReach).has_value();
}

// Snapping can take a point off a slope, so it is moved back, straight along the grid plane's normal.
// Where that is past the slope's edge, it stays where the surface was hit.
Vec3d SnappedAcrossSurface(const EditorScene& scene, const SurfaceHit& surface, const GridSettings& grid)
{
    const GridPlane plane = GridForAxis(surface.Normal);
    const Vec3d snapped = GridThrough(plane, surface.Point, grid).Snap(surface.Point);
    const Vec3d planeNormal = plane.AxisU.Cross(plane.AxisV);
    const float offSurface = (surface.Point - snapped).Dot(surface.Normal);
    const Vec3d onPlane = snapped + planeNormal * (offSurface / planeNormal.Dot(surface.Normal));
    constexpr float kLevel = 1e-4f;
    const bool leavesTheSurface = std::abs(offSurface) > kLevel && !ReachesTo(scene, surface, onPlane);
    return leavesTheSurface ? surface.Point : onPlane;
}

PlacementSite SiteStandingAt(Vec3d point, Vec3d surfaceNormal, PlacementStance stance)
{
    return stance == PlacementStance::Upright ? UprightSite(point) : SiteOnSurface(point, surfaceNormal);
}

bool HasRoundCollider(const EditorScene& scene, EntityId entity)
{
    const Collider* collider = scene.GetRegistry().Components.TryGetIfRegistered<Collider>(entity);
    return collider != nullptr && collider->Shape.Type != CollisionShapeType::Box;
}

// Snapping sideways would take the point off a round body: its normal holds only where it was hit.
bool SnapsToGrid(const EditorScene& scene, EntityId body)
{
    return !IsDynamicBody(scene, body) && !HasRoundCollider(scene, body);
}
} // namespace

std::optional<PlacementSite> SiteOnBrushOrGrid(const EditorScene& scene, const std::optional<SurfaceHit>& surface,
                                               const std::optional<Vec3d>& gridPoint, const GridSettings& grid,
                                               PlacementStance stance)
{
    if (surface.has_value())
        return SiteStandingAt(SnappedAcrossSurface(scene, *surface, grid), surface->Normal, stance);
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
        const Vec3d point = SnapsToGrid(scene, body->Entity) ? SnappedAcrossSurface(scene, struck, grid) : struck.Point;
        return PlacementLanding{ .Site = SiteStandingAt(point, struck.Normal, stance), .On = body->Entity };
    }
    const std::optional<PlacementSite> site =
        SiteOnBrushOrGrid(scene, surface, picking.ProjectPointToGrid(viewport, pixel, grid), grid, stance);
    if (!site)
        return std::nullopt;
    return PlacementLanding{ .Site = *site, .On = surface ? surface->Entity : EntityId{} };
}
