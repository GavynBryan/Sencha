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

// Corners that make the same slab as the tile's: those whose value moves no edge of it are 255 or 0.
[[nodiscard]] FluidSolidCornerWords FluidSolidOutline(const FluidSolidTile& tile);

// The slab a tile holds: its top, its underside straight below, and a wall wherever it ends inside the tile. In the
// tile's frame, its first corner at zero and the fluid's level at y = 0, u along x and v along z. Where it reaches the
// tile's edge the next tile goes on.
struct FluidSolidSlab
{
    // Two of Top, in the order that goes round the solid with it on the left, seen from above.
    struct Wall
    {
        std::uint32_t From = 0;
        std::uint32_t To = 0;
    };

    std::vector<Vec3d> Top; // each point once
    std::vector<std::uint32_t> TopFaces; // three of Top to a triangle, facing up
    std::vector<Wall> Walls;
    float Thickness = 0.0f;
};

[[nodiscard]] FluidSolidSlab FluidSolidSlabOf(const FluidSolidTile& tile, const FluidSolid& solid);

// All of a slab's faces, turned out, three indices to a triangle.
struct FluidSolidSurface
{
    std::vector<Vec3d> Points;
    std::vector<std::uint32_t> Indices;
};

[[nodiscard]] FluidSolidSurface SurfaceOf(const FluidSolidSlab& slab);
