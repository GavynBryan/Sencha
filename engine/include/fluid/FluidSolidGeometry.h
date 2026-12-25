#pragma once

#include <assets/static_mesh/MeshGeometry.h>
#include <math/Vec.h>

struct FluidSolid;
struct FluidSolidTile;

// The slab of FluidSolidTriangles as a mesh in one section, each face lit flat. Its texture coordinates are metres
// along the face, and count from `corner`, where the tile's first corner is along its u and v, so that the picture on
// one tile goes on over the next. Empty when none of the tile is solid.
[[nodiscard]] MeshGeometry FluidSolidGeometry(const FluidSolidTile& tile, const FluidSolid& solid, Vec2d corner);
