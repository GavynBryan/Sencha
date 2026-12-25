#include <physics/FluidSolidShape.h>

#include <array>
#include <cstddef>

namespace
{
struct OutlinePoint
{
    Vec3d At; // at the fluid's level
    // The outline leaves the cell's edge here and cuts across it to the next point.
    bool StartsWall = false;
};

// The solid part of one cell, in the order (0,0), (1,0), (1,1), (0,1) goes round it.
struct CellOutline
{
    std::array<OutlinePoint, 8> Points;
    std::size_t Count = 0;

    void Add(const OutlinePoint& point) { Points[Count++] = point; }
};

Vec3d CornerAt(int u, int v)
{
    return Vec3d(static_cast<float>(u) * kFluidSolidCellMetres, 0.0f, static_cast<float>(v) * kFluidSolidCellMetres);
}

CellOutline OutlineOf(const FluidSolidTile& tile, int u, int v)
{
    const std::array<Vec2i, 4> around = { Vec2i(u, v), Vec2i(u + 1, v), Vec2i(u + 1, v + 1), Vec2i(u, v + 1) };
    CellOutline outline;
    for (std::size_t side = 0; side < around.size(); ++side)
    {
        const Vec2i from = around[side];
        const Vec2i to = around[(side + 1) % around.size()];
        const int fromValue = tile.At(from.X, from.Y);
        const int toValue = tile.At(to.X, to.Y);
        const bool fromSolid = fromValue >= kFluidSolidFrom;
        const bool toSolid = toValue >= kFluidSolidFrom;
        const Vec3d start = CornerAt(from.X, from.Y);
        if (fromSolid)
            outline.Add({ .At = start });
        if (fromSolid == toSolid)
            continue;
        const float along = static_cast<float>(kFluidSolidFrom - fromValue) / static_cast<float>(toValue - fromValue);
        outline.Add({ .At = start + (CornerAt(to.X, to.Y) - start) * along, .StartsWall = fromSolid });
    }
    return outline;
}

void AddSlab(const CellOutline& outline, const Vec3d& top, const Vec3d& underside, std::vector<Vec3d>& triangles)
{
    const auto at = [&](std::size_t index) { return outline.Points[index % outline.Count]; };
    for (std::size_t next = 1; next + 1 < outline.Count; ++next)
    {
        const Vec3d a = at(0).At;
        const Vec3d b = at(next).At;
        const Vec3d c = at(next + 1).At;
        triangles.insert(triangles.end(), { a + top, c + top, b + top, a + underside, b + underside, c + underside });
    }
    for (std::size_t index = 0; index < outline.Count; ++index)
    {
        if (!at(index).StartsWall)
            continue;
        const Vec3d from = at(index).At;
        const Vec3d to = at(index + 1).At;
        triangles.insert(triangles.end(), { to + underside, from + underside, from + top,
                                            to + underside, from + top, to + top });
    }
}
} // namespace

bool AnySolid(const FluidSolidTile& tile)
{
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            if (tile.At(u, v) >= kFluidSolidFrom)
                return true;
    return false;
}

std::vector<Vec3d> FluidSolidTriangles(const FluidSolidTile& tile, const FluidSolid& solid)
{
    const Vec3d top(0.0f, solid.Rise, 0.0f);
    const Vec3d underside(0.0f, solid.Rise - solid.Thickness, 0.0f);
    std::vector<Vec3d> triangles;
    for (int v = 0; v < kFluidSolidCells; ++v)
        for (int u = 0; u < kFluidSolidCells; ++u)
            if (const CellOutline outline = OutlineOf(tile, u, v); outline.Count > 0)
                AddSlab(outline, top, underside, triangles);
    return triangles;
}
