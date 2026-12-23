#include "PlacementResolver.h"

#include "document/JointAuthoring.h"
#include "viewport/GridSettings.h"
#include "viewport/ViewportOrientation.h"

namespace
{
Vec3d SnappedAcross(const SurfaceHit& surface, const GridSettings& grid)
{
    return GridThrough(GridForAxis(surface.Normal), surface.Point, grid).Snap(surface.Point);
}

// Snapping across a slope leaves it, so `snapped` goes back to it along the lattice's depth.
Vec3d LaidOnSurface(const SurfaceHit& surface, Vec3d snapped)
{
    const GridPlane lattice = GridForAxis(surface.Normal);
    const Vec3d depth = lattice.AxisU.Cross(lattice.AxisV);
    return snapped + depth * ((surface.Point - snapped).Dot(surface.Normal) / depth.Dot(surface.Normal));
}

PlacementSite SiteStandingOn(const SurfaceHit& surface, Vec3d point, PlacementStance stance)
{
    if (stance == PlacementStance::Upright)
        return UprightSite(point);
    return SiteOnSurface(LaidOnSurface(surface, point), surface.Normal);
}
} // namespace

std::optional<PlacementSite> ResolvePlacementSite(const std::optional<SurfaceHit>& surface,
                                                  const std::optional<Vec3d>& gridPoint, const GridSettings& grid,
                                                  PlacementStance stance)
{
    if (surface.has_value())
        return SiteStandingOn(*surface, SnappedAcross(*surface, grid), stance);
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
        // What cannot move is level, and takes the lattice as a brush does.
        const Vec3d point = IsDynamicBody(scene, body->Entity) ? struck.Point : SnappedAcross(struck, grid);
        return PlacementLanding{ .Site = SiteStandingOn(struck, point, stance), .On = body->Entity };
    }
    const std::optional<PlacementSite> site =
        ResolvePlacementSite(surface, picking.ProjectPointToGrid(viewport, pixel, grid), grid, stance);
    if (!site)
        return std::nullopt;
    return PlacementLanding{ .Site = *site, .On = surface ? surface->Entity : EntityId{} };
}
