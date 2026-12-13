#include "PlanarRegion.h"

#include <math/geometry/Segment.h>

#include <algorithm>
#include <cstddef>

namespace
{
    std::vector<Vec2d> Positions(const std::vector<RegionCorner>& ring)
    {
        std::vector<Vec2d> points;
        points.reserve(ring.size());
        for (const RegionCorner& corner : ring)
            points.push_back(corner.Position);
        return points;
    }
}

std::optional<std::vector<std::vector<RegionCorner>>> SimpleRegionPieces(
    std::span<const std::vector<RegionCorner>> input, float tolerance, float weld)
{
    std::vector<std::vector<RegionCorner>> rings(input.begin(), input.end());
    std::vector<std::vector<Vec2d>> points;
    points.reserve(rings.size());
    for (std::vector<RegionCorner>& ring : rings)
    {
        std::vector<Vec2d> ringPoints = Positions(ring);
        if (PolygonSignedArea(ringPoints) < 0.0f)
        {
            std::reverse(ring.begin(), ring.end());
            std::reverse(ringPoints.begin(), ringPoints.end());
        }
        points.push_back(std::move(ringPoints));
    }

    std::vector<int> depth(rings.size(), 0);
    std::vector<int> parent(rings.size(), -1);
    for (std::size_t i = 0; i < rings.size(); ++i)
        for (std::size_t j = 0; j < rings.size(); ++j)
            if (i != j && ClassifyPointInPolygon2D(points[j], points[i].front(), tolerance) == PointPolygonRelation::Inside)
            {
                ++depth[i];
                if (parent[i] < 0
                    || ClassifyPointInPolygon2D(points[static_cast<std::size_t>(parent[i])], points[j].front(), tolerance)
                           == PointPolygonRelation::Inside)
                    parent[i] = static_cast<int>(j);
            }

    const auto cornerAt = [&](Vec2d q) {
        for (const std::vector<RegionCorner>& ring : rings)
            for (const RegionCorner& corner : ring)
                if ((corner.Position - q).SqrMagnitude() <= weld * weld)
                    return RegionCorner{ corner.Vertex, q };
        return RegionCorner{ kNoSource, q };
    };

    std::vector<std::vector<RegionCorner>> pieces;
    for (std::size_t i = 0; i < rings.size(); ++i)
    {
        if (depth[i] % 2 != 0)
            continue;
        std::vector<std::vector<Vec2d>> holes;
        for (std::size_t j = 0; j < rings.size(); ++j)
            if (parent[j] == static_cast<int>(i) && depth[j] % 2 == 1)
                holes.push_back(points[j]);
        if (holes.empty())
        {
            pieces.push_back(rings[i]);
            continue;
        }
        const SurroundResult surround = SurroundPolygonsWithHoles(points[i], holes, tolerance);
        if (surround.Status != CarveStatus::Ok)
            return std::nullopt;
        for (const std::vector<Vec2d>& piece : surround.Pieces)
        {
            std::vector<RegionCorner> corners;
            corners.reserve(piece.size());
            for (const Vec2d& q : piece)
                corners.push_back(cornerAt(q));
            pieces.push_back(std::move(corners));
        }
    }
    return pieces;
}

void InsertOnCollinearEdges(BrushMesh& mesh, std::uint32_t vertex, float tolerance)
{
    const Vec3d point = mesh.Vertices[vertex].Position;
    for (BrushFace& face : mesh.Faces)
    {
        for (std::size_t i = 0; i < face.Loop.size(); ++i)
        {
            const Vec3d a = mesh.Vertices[face.Loop[i]].Position;
            const Vec3d b = mesh.Vertices[face.Loop[(i + 1) % face.Loop.size()]].Position;
            if (face.Loop[i] == vertex || face.Loop[(i + 1) % face.Loop.size()] == vertex
                || Vec3d::SqrDistance(a, point) <= tolerance * tolerance
                || Vec3d::SqrDistance(b, point) <= tolerance * tolerance)
                continue;
            // Off both ends, so on the segment means inside it.
            if (SqrDistanceToSegment(point, a, b) > tolerance * tolerance)
                continue;
            face.Loop.insert(face.Loop.begin() + static_cast<std::ptrdiff_t>(i) + 1, vertex);
            ++i;
        }
    }
}
