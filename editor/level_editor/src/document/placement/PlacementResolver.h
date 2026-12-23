#pragma once

#include "PlacementSite.h"

#include "viewport/Picking.h"

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <optional>

class EditorScene;
struct EditorViewport;
struct GridSettings;

// Where a pointer lands a placement, and on what: a brush or an entity's body,
// or nothing on the grid.
struct PlacementLanding
{
    PlacementSite Site;
    EntityId On{};
};

// Where a placement belongs, given what is under the pointer: on the nearest
// surface as `stance` says, snapped across it on `grid`'s lattice, else upright at
// the (already snapped) grid point. Nullopt when there is neither.
[[nodiscard]] std::optional<PlacementSite> ResolvePlacementSite(const std::optional<SurfaceHit>& surface,
                                                                const std::optional<Vec3d>& gridPoint,
                                                                const GridSettings& grid, PlacementStance stance);

// A body in front of the surface is landed on where the pointer meets it. One that
// can move, a dynamic body, is met exactly, on no lattice. One that cannot is level
// like a brush, and snapped across the way it faces as a surface is, unless it is round
// and the placement aligns to it.
[[nodiscard]] std::optional<PlacementLanding> PlacementLandingAt(const PickingService& picking,
                                                                 const EditorViewport& viewport, Vec2d pixel,
                                                                 const EditorScene& scene, const GridSettings& grid,
                                                                 PlacementStance stance);
