#include <physics/FluidSolidShape.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace
{
bool IsSolid(const FluidSolidTile& tile, Vec2i corner)
{
    return tile.At(corner.X, corner.Y) >= kFluidSolidFrom;
}

struct OutlinePoint
{
    std::uint32_t Point = 0; // of FluidSolidSlab::Top
    // The outline leaves the cell's edge here and cuts across it to the next point.
    bool StartsWall = false;
};

// The solid part of one cell, in the order (0,0), (1,0), (1,1), (0,1) goes round it.
struct CellOutline
{
    std::array<OutlinePoint, 8> Points;
    std::size_t Count = 0;

    void Add(const OutlinePoint& point)
    {
        if (Count > 0 && Points[Count - 1].Point == point.Point)
            Points[Count - 1].StartsWall |= point.StartsWall;
        else
            Points[Count++] = point;
    }
    void Close()
    {
        if (Count < 2 || Points[0].Point != Points[Count - 1].Point)
            return;
        Points[0].StartsWall |= Points[Count - 1].StartsWall;
        --Count;
    }
};

// Builds a slab cell by cell. Cells side by side share the points between them.
class SlabBuilder
{
public:
    SlabBuilder(const FluidSolidTile& tile, const FluidSolid& solid)
        : Tile(tile)
        , Rise(solid.Rise)
    {
        AtCorner.fill(kNone);
        AlongU.fill(kNone);
        AlongV.fill(kNone);
        Slab.Thickness = solid.Thickness;
    }

    void AddCell(int u, int v)
    {
        const CellOutline outline = OutlineOf(u, v);
        for (std::size_t next = 1; next + 1 < outline.Count; ++next)
            for (const std::size_t index : { std::size_t{ 0 }, next + 1, next })
                Slab.TopFaces.push_back(outline.Points[index].Point);
        for (std::size_t index = 0; index < outline.Count; ++index)
        {
            const std::uint32_t to = outline.Points[(index + 1) % outline.Count].Point;
            if (outline.Points[index].StartsWall && outline.Points[index].Point != to)
                Slab.Walls.push_back({ .From = outline.Points[index].Point, .To = to });
        }
    }

    [[nodiscard]] FluidSolidSlab Take() { return std::move(Slab); }

private:
    static constexpr std::uint32_t kNone = UINT32_MAX;
    // One for each corner: its own point, or the one on the edge from it to the next corner along u or v.
    using PointByCorner = std::array<std::uint32_t, kFluidSolidCorners * kFluidSolidCorners>;

    CellOutline OutlineOf(int u, int v)
    {
        const std::array<Vec2i, 4> around = { Vec2i(u, v), Vec2i(u + 1, v), Vec2i(u + 1, v + 1), Vec2i(u, v + 1) };
        CellOutline outline;
        for (std::size_t side = 0; side < around.size(); ++side)
        {
            const Vec2i from = around[side];
            const Vec2i to = around[(side + 1) % around.size()];
            const bool fromSolid = IsSolid(Tile, from);
            if (fromSolid)
                outline.Add({ .Point = PointAt(from) });
            if (fromSolid != IsSolid(Tile, to))
                outline.Add({ .Point = PointBetween(from, to), .StartsWall = fromSolid });
        }
        outline.Close();
        return outline;
    }

    static std::size_t IndexOf(Vec2i corner)
    {
        return static_cast<std::size_t>(corner.Y * kFluidSolidCorners + corner.X);
    }

    std::uint32_t PointAt(Vec2i corner)
    {
        return Made(AtCorner[IndexOf(corner)], static_cast<float>(corner.X), static_cast<float>(corner.Y));
    }

    // Where the value between two corners side by side, one of them solid, is kFluidSolidFrom.
    std::uint32_t PointBetween(Vec2i a, Vec2i b)
    {
        const bool alongU = a.Y == b.Y;
        const Vec2i first(std::min(a.X, b.X), std::min(a.Y, b.Y));
        const Vec2i second = first + (alongU ? Vec2i(1, 0) : Vec2i(0, 1));
        const int from = Tile.At(first.X, first.Y);
        const int to = Tile.At(second.X, second.Y);
        if (from == kFluidSolidFrom)
            return PointAt(first);
        if (to == kFluidSolidFrom)
            return PointAt(second);
        const float along = static_cast<float>(kFluidSolidFrom - from) / static_cast<float>(to - from);
        return Made((alongU ? AlongU : AlongV)[IndexOf(first)], static_cast<float>(first.X) + (alongU ? along : 0.0f),
                    static_cast<float>(first.Y) + (alongU ? 0.0f : along));
    }

    std::uint32_t Made(std::uint32_t& point, float u, float v)
    {
        if (point == kNone)
        {
            point = static_cast<std::uint32_t>(Slab.Top.size());
            Slab.Top.emplace_back(u * kFluidSolidCellMetres, Rise, v * kFluidSolidCellMetres);
        }
        return point;
    }

    const FluidSolidTile& Tile;
    float Rise;
    FluidSolidSlab Slab;
    PointByCorner AtCorner;
    PointByCorner AlongU;
    PointByCorner AlongV;
};
} // namespace

bool AnySolid(const FluidSolidTile& tile)
{
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            if (tile.At(u, v) >= kFluidSolidFrom)
                return true;
    return false;
}

FluidSolidCornerWords FluidSolidOutline(const FluidSolidTile& tile)
{
    FluidSolidTile outline;
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
        {
            const bool solid = IsSolid(tile, Vec2i(u, v));
            const bool atEdge = (u > 0 && IsSolid(tile, Vec2i(u - 1, v)) != solid)
                || (u + 1 < kFluidSolidCorners && IsSolid(tile, Vec2i(u + 1, v)) != solid)
                || (v > 0 && IsSolid(tile, Vec2i(u, v - 1)) != solid)
                || (v + 1 < kFluidSolidCorners && IsSolid(tile, Vec2i(u, v + 1)) != solid);
            outline.Set(u, v, atEdge ? tile.At(u, v) : static_cast<std::uint8_t>(solid ? 255 : 0));
        }
    return outline.Corners;
}

FluidSolidSlab FluidSolidSlabOf(const FluidSolidTile& tile, const FluidSolid& solid)
{
    SlabBuilder slab(tile, solid);
    for (int v = 0; v < kFluidSolidCells; ++v)
        for (int u = 0; u < kFluidSolidCells; ++u)
            slab.AddCell(u, v);
    return slab.Take();
}

FluidSolidSurface SurfaceOf(const FluidSolidSlab& slab)
{
    const auto below = static_cast<std::uint32_t>(slab.Top.size());
    FluidSolidSurface surface;
    surface.Points = slab.Top;
    surface.Points.reserve(slab.Top.size() * 2);
    for (const Vec3d& point : slab.Top)
        surface.Points.push_back(point - Vec3d(0.0f, slab.Thickness, 0.0f));
    surface.Indices = slab.TopFaces;
    surface.Indices.reserve(slab.TopFaces.size() * 2 + slab.Walls.size() * 6);
    for (std::size_t face = 0; face < slab.TopFaces.size(); face += 3)
        for (const std::size_t corner : { face, face + 2, face + 1 })
            surface.Indices.push_back(below + slab.TopFaces[corner]);
    for (const auto& [from, to] : slab.Walls)
        for (const std::uint32_t corner : { below + to, below + from, from, below + to, from, to })
            surface.Indices.push_back(corner);
    return surface;
}
