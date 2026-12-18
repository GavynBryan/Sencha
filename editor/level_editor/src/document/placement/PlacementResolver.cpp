#include "PlacementResolver.h"

#include "document/JointAuthoring.h"
#include "viewport/GridSettings.h"
#include "viewport/ViewportOrientation.h"

std::optional<PlacementSite> ResolvePlacementSite(const std::optional<SurfaceHit>& surface,
                                                  const std::optional<Vec3d>& gridPoint, const GridSettings& grid)
{
    // On a surface, snapped across it at its own height, on the working lattice.
    if (surface.has_value())
        return UprightSite(GridThrough(GridForAxis(surface->Normal), surface->Point, grid).Snap(surface->Point));
    if (gridPoint.has_value())
        return UprightSite(*gridPoint);
    return std::nullopt;
}

std::optional<PlacementLanding> PlacementLandingAt(const PickingService& picking, const EditorViewport& viewport,
                                                   Vec2d pixel, const EditorScene& scene, const GridSettings& grid)
{
    const std::optional<SurfaceHit> surface = picking.PickSurface(viewport, pixel, scene);
    const std::optional<BodyHit> body = picking.PickBody(viewport, pixel, scene);
    if (body && (!surface || body->Distance < surface->Distance))
    {
        if (IsDynamicBody(scene, body->Entity))
            return PlacementLanding{ .Site = UprightSite(body->Point), .On = body->Entity };
        // What cannot move is level, and takes the lattice as a brush does.
        const SurfaceHit struck{ .Point = body->Point, .Normal = body->Normal, .Entity = body->Entity,
                                 .Distance = body->Distance };
        return PlacementLanding{ .Site = ResolvePlacementSite(struck, std::nullopt, grid)
                                             .value_or(UprightSite(body->Point)),
                                 .On = body->Entity };
    }
    const std::optional<PlacementSite> site =
        ResolvePlacementSite(surface, picking.ProjectPointToGrid(viewport, pixel, grid), grid);
    if (!site)
        return std::nullopt;
    return PlacementLanding{ .Site = *site, .On = surface ? surface->Entity : EntityId{} };
}
