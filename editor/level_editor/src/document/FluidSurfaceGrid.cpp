#include "FluidSurfaceGrid.h"

#include <math/geometry/3d/OrthonormalBasis.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace
{
    // Metres. A corner this near a line is on it: a cut there would leave a sliver.
    constexpr float kOnLine = 1e-4f;

    struct Corner
    {
        StaticMeshVertex Vertex;
        // Its place across the world's grid, in metres.
        std::array<float, 2> At{};
    };
    using Polygon = std::vector<Corner>;

    // Where the edge between two corners meets a line of the grid. The same for both triangles
    // that share the edge, whichever way round each has it.
    Corner MeetLine(const Corner& a, const Corner& b, std::size_t axis, float line)
    {
        const bool ordered = a.At[axis] < b.At[axis];
        const Corner& from = ordered ? a : b;
        const Corner& to = ordered ? b : a;
        const float along = (line - from.At[axis]) / (to.At[axis] - from.At[axis]);
        Corner met = from;
        met.Vertex.Position += (to.Vertex.Position - from.Vertex.Position) * along;
        met.Vertex.Uv0 += (to.Vertex.Uv0 - from.Vertex.Uv0) * along;
        met.At[1 - axis] += (to.At[1 - axis] - from.At[1 - axis]) * along;
        met.At[axis] = line;
        return met;
    }

    // The part of a convex polygon on one side of a line: below it for a `side` of -1, above for 1.
    Polygon PartBeside(const Polygon& polygon, std::size_t axis, float line, float side)
    {
        const auto beyond = [&](const Corner& corner) {
            const float distance = (corner.At[axis] - line) * side;
            return std::abs(distance) <= kOnLine ? 0.0f : distance;
        };
        Polygon part;
        bool reachesIn = false;
        for (std::size_t index = 0; index < polygon.size(); ++index)
        {
            const Corner& here = polygon[index];
            const Corner& next = polygon[(index + 1) % polygon.size()];
            const float from = beyond(here);
            const float to = beyond(next);
            if (from >= 0.0f)
                part.push_back(here);
            reachesIn = reachesIn || from > 0.0f;
            if (from * to < 0.0f)
                part.push_back(MeetLine(here, next, axis, line));
        }
        return reachesIn ? part : Polygon{};
    }

    // Splits a polygon along every line of one axis that crosses it, calling `visit` with each strip.
    template <typename Visit>
    void ForEachStrip(Polygon polygon, std::size_t axis, float cell, Visit&& visit)
    {
        const auto [low, high] = std::ranges::minmax(polygon, {}, [axis](const Corner& corner) { return corner.At[axis]; });
        const auto last = static_cast<std::int64_t>(std::ceil((high.At[axis] - kOnLine) / cell));
        for (auto line = static_cast<std::int64_t>(std::floor((low.At[axis] + kOnLine) / cell)) + 1;
             line < last && !polygon.empty(); ++line)
        {
            const float at = static_cast<float>(line) * cell;
            visit(PartBeside(polygon, axis, at, -1.0f));
            polygon = PartBeside(polygon, axis, at, 1.0f);
        }
        visit(polygon);
    }

    void AppendFan(const Polygon& polygon, std::vector<StaticMeshVertex>& triangles)
    {
        for (std::size_t corner = 2; corner < polygon.size(); ++corner)
            for (const std::size_t index : { std::size_t{ 0 }, corner - 1, corner })
                triangles.push_back(polygon[index].Vertex);
    }

    float AreaOf(std::span<const CookFace> faces, const Transform3f& toWorld)
    {
        float area = 0.0f;
        for (const CookFace& face : faces)
            for (std::size_t first = 0; first + 2 < face.Triangles.size(); first += 3)
            {
                const Vec3d a = toWorld.TransformPoint(face.Triangles[first].Position);
                const Vec3d b = toWorld.TransformPoint(face.Triangles[first + 1].Position);
                const Vec3d c = toWorld.TransformPoint(face.Triangles[first + 2].Position);
                area += (b - a).Cross(c - a).Magnitude() * 0.5f;
            }
        return area;
    }
}

float CellFor(std::span<const CookFace> faces, const Transform3f& toWorld, float asked)
{
    if (asked <= 0.0f)
        return 0.0f;
    const float least = std::sqrt(AreaOf(faces, toWorld) / static_cast<float>(kMaxFluidSurfaceCells));
    return std::max(std::clamp(asked, kMinFluidSurfaceCell, kMaxFluidSurfaceCell), least);
}

bool MovesByWholeCells(const Vec3d& offset, const Vec3d& up, float cell)
{
    const auto [across, along] = OrthonormalBasisOf(up);
    return std::ranges::all_of(std::array{ across.Dot(offset), along.Dot(offset) }, [cell](float moved) {
        return std::abs(std::remainder(moved, cell)) <= kOnLine;
    });
}

std::vector<CookFace> CutIntoCells(std::vector<CookFace> faces, const Transform3f& toWorld, const Vec3d& up, float cell)
{
    const auto [across, along] = OrthonormalBasisOf(up);
    for (CookFace& face : faces)
    {
        std::vector<StaticMeshVertex> cut;
        for (std::size_t first = 0; first + 2 < face.Triangles.size(); first += 3)
        {
            Polygon triangle;
            for (const StaticMeshVertex& vertex : std::span(face.Triangles).subspan(first, 3))
            {
                const Vec3d world = toWorld.TransformPoint(vertex.Position);
                triangle.push_back({ .Vertex = vertex, .At = { across.Dot(world), along.Dot(world) } });
            }
            ForEachStrip(std::move(triangle), 0, cell, [&](const Polygon& strip) {
                if (!strip.empty())
                    ForEachStrip(strip, 1, cell, [&](const Polygon& square) { AppendFan(square, cut); });
            });
        }
        face.Triangles = std::move(cut);
    }
    return faces;
}
