#pragma once

#include <math/Vec.h>
#include <physics/components/FluidSolid.h>
#include <physics/components/FluidSolidTile.h>

#include <cstdint>
#include <vector>

inline constexpr float kFluidSolidCellMetres = 0.5f;
inline constexpr int kFluidSolidCells = kFluidSolidCorners - 1;
inline constexpr float kFluidSolidTileMetres = kFluidSolidCellMetres * static_cast<float>(kFluidSolidCells);
inline constexpr std::uint8_t kFluidSolidFrom = 128;

[[nodiscard]] bool AnySolid(const FluidSolidTile& tile);

// The slab a tile holds, three positions to a triangle, facing out: its top, its underside and a wall
// wherever it ends inside the tile. In the tile's frame, its first corner at zero and the fluid's level at
// y = 0, u along x and v along z. Where it reaches the tile's edge the next tile goes on.
[[nodiscard]] std::vector<Vec3d> FluidSolidTriangles(const FluidSolidTile& tile, const FluidSolid& solid);
