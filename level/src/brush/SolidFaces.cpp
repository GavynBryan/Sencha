#include "SolidFaces.h"

#include "PlanarRegion.h"

#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <map>
#include <utility>

namespace
{
    constexpr float kRegionTolerance = 1e-5f;

    // The plane normal of a face group: its triangles' area-weighted normals,
    // which all agree in orientation, unlike its outer and hole loops.
    Vec3dd GroupNormal(const SolidTriangles& boundary, std::span<const std::uint32_t> triangles)
    {
        Vec3dd sum{ 0.0, 0.0, 0.0 };
        for (std::uint32_t t : triangles)
        {
            const std::array<std::uint32_t, 3>& tri = boundary.Triangles[t];
            const Vec3dd& a = boundary.Positions[tri[0]];
            sum += (boundary.Positions[tri[1]] - a).Cross(boundary.Positions[tri[2]] - a);
        }
        return sum.SqrMagnitude() > 0.0 ? sum.Normalized() : sum;
    }

    // A corner of a boundary loop at a point the loop passes more than once.
    // The solver leaves such a point, where its surface pinches, as one vertex
    // per side with the same bits, so a side's faces close up only among
    // themselves: which vertex a face is to use there depends on the corner.
    struct PinchedCorner
    {
        std::uint32_t Vertex = 0;
        std::uint32_t Before = 0;
        std::uint32_t After = 0;
    };

    // Adds `loop` to `loops` as loops none of which passes a point twice, and
    // its corners at such points to `pinched`.
    void PartAtRepeats(const SolidTriangles& boundary, const std::vector<std::uint32_t>& loop,
                       std::vector<std::vector<std::uint32_t>>& loops, std::vector<PinchedCorner>& pinched)
    {
        const auto samePoint = [&](std::uint32_t a) {
            return [&boundary, a](std::uint32_t b) { return boundary.Positions[a] == boundary.Positions[b]; };
        };
        std::vector<std::uint32_t> open;
        for (const std::uint32_t v : loop)
        {
            const auto first = std::ranges::find_if(open, samePoint(v));
            if (first == open.end())
            {
                open.push_back(v);
                continue;
            }
            if (open.end() - first >= 3)
                loops.emplace_back(first, open.end());
            open.erase(first + 1, open.end());
        }
        const bool parted = open.size() != loop.size();
        if (open.size() >= 3)
            loops.push_back(std::move(open));
        if (!parted)
            return;
        for (std::size_t i = 0; i < loop.size(); ++i)
            if (std::ranges::count_if(loop, samePoint(loop[i])) > 1)
                pinched.push_back({ loop[i], loop[(i + loop.size() - 1) % loop.size()], loop[(i + 1) % loop.size()] });
    }

    // Takes out of `loop` each tip it runs out to and straight back from: the
    // solver leaves one, of no width, where two surfaces coincide up to rounding.
    void DropSpikes(const SolidTriangles& boundary, std::vector<std::uint32_t>& loop)
    {
        constexpr double kWeld = kSolidFaceWeld;
        const auto isTip = [&](std::size_t i) {
            const Vec3dd& tip = boundary.Positions[loop[i]];
            Vec3dd nearer = boundary.Positions[loop[(i + loop.size() - 1) % loop.size()]];
            Vec3dd farther = boundary.Positions[loop[(i + 1) % loop.size()]];
            if ((farther - tip).SqrMagnitude() < (nearer - tip).SqrMagnitude())
                std::swap(nearer, farther);
            return (nearer - tip).SqrMagnitude() > kWeld * kWeld
                && SqrDistanceToSegment(nearer, tip, farther) <= kWeld * kWeld;
        };
        for (std::size_t i = 0, level = 0; loop.size() >= 3 && level < loop.size();)
        {
            if (isTip(i))
            {
                loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
                i = i == 0 ? 0 : i - 1;
                level = 0;
                continue;
            }
            i = (i + 1) % loop.size();
            ++level;
        }
    }

    // A face group's boundary as closed loops of result vertices, traced around
    // each vertex through the group's own triangles so two loops meeting at a
    // vertex come out as two loops. None passes a point twice: where the
    // region pinches to a point, as at a hole touching its outline, the trace
    // goes by it once per side, and is parted there.
    std::vector<std::vector<std::uint32_t>> BoundaryLoops(const SolidTriangles& boundary,
                                                          std::span<const std::uint32_t> triangles,
                                                          std::vector<PinchedCorner>& pinched)
    {
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> edgeTriangle;
        for (std::uint32_t t : triangles)
        {
            const std::array<std::uint32_t, 3>& tri = boundary.Triangles[t];
            for (int c = 0; c < 3; ++c)
                edgeTriangle[{ tri[c], tri[(c + 1) % 3] }] = t;
        }
        const auto nextAfter = [&](std::uint32_t t, std::uint32_t from) {
            const std::array<std::uint32_t, 3>& tri = boundary.Triangles[t];
            for (int c = 0; c < 3; ++c)
                if (tri[c] == from)
                    return tri[(c + 1) % 3];
            return from;
        };

        std::map<std::pair<std::uint32_t, std::uint32_t>, bool> visited;
        std::vector<std::vector<std::uint32_t>> loops;
        for (const auto& [edge, triangle] : edgeTriangle)
        {
            if (edgeTriangle.contains({ edge.second, edge.first }) || visited[edge])
                continue;
            std::vector<std::uint32_t> loop;
            std::pair<std::uint32_t, std::uint32_t> current = edge;
            std::uint32_t currentTriangle = triangle;
            while (!visited[current])
            {
                visited[current] = true;
                loop.push_back(current.first);
                const std::uint32_t pivot = current.second;
                std::uint32_t t = currentTriangle;
                std::uint32_t out = nextAfter(t, pivot);
                for (std::size_t guard = 0; guard <= triangles.size(); ++guard)
                {
                    const auto twin = edgeTriangle.find({ out, pivot });
                    if (twin == edgeTriangle.end())
                        break;
                    t = twin->second;
                    out = nextAfter(t, pivot);
                }
                current = { pivot, out };
                currentTriangle = t;
            }
            DropSpikes(boundary, loop);
            PartAtRepeats(boundary, loop, loops, pinched);
        }
        return loops;
    }

    std::uint64_t PositionKey(const Vec3d& p)
    {
        // Adding zero folds -0 into +0, which compare equal but differ in bits.
        std::uint64_t hash = kFnv1aOffsetBasis;
        HashFnv1aValue(hash, p + Vec3d{ 0.0f, 0.0f, 0.0f });
        return hash;
    }
}

double SolidTriangleArea(const SolidTriangles& boundary, std::size_t t)
{
    const std::array<std::uint32_t, 3>& tri = boundary.Triangles[t];
    const Vec3dd& a = boundary.Positions[tri[0]];
    return (boundary.Positions[tri[1]] - a).Cross(boundary.Positions[tri[2]] - a).Magnitude() * 0.5;
}

std::optional<SolidFaceRegion> SolidFaceRegionOf(const SolidTriangles& boundary,
                                                 std::span<const std::uint32_t> triangles,
                                                 PointPool<Vec3d>& minted)
{
    SolidFaceRegion region;
    std::vector<PinchedCorner> pinched;
    region.Loops = BoundaryLoops(boundary, triangles, pinched);
    if (region.Loops.empty())
        return region;
    region.Normal = GroupNormal(boundary, triangles);

    if (region.Loops.size() == 1)
    {
        region.Pieces.push_back(region.Loops.front());
        return region;
    }

    // Framed at the face itself: the 2D work is in floats, which would lose
    // its corners' precision at their distance from the world's origin.
    const PlaneFramed frame(region.Normal, boundary.Positions[region.Loops.front().front()]);
    std::vector<std::vector<RegionCorner>> rings;
    for (const std::vector<std::uint32_t>& loop : region.Loops)
    {
        std::vector<RegionCorner> ring;
        for (std::uint32_t v : loop)
            ring.push_back(RegionCorner{ v, frame.To(boundary.Positions[v]).As<float>() });
        rings.push_back(std::move(ring));
    }
    std::optional<std::vector<std::vector<RegionCorner>>> simple =
        SimpleRegionPieces(rings, kRegionTolerance, kSolidFaceWeld);
    if (!simple.has_value())
        return std::nullopt;
    for (const std::vector<RegionCorner>& piece : *simple)
    {
        std::vector<std::uint32_t> points;
        points.reserve(piece.size());
        for (const RegionCorner& corner : piece)
        {
            if (corner.Vertex != kNoSource)
            {
                points.push_back(corner.Vertex);
                continue;
            }
            const Vec3dd p = frame.From(corner.Position.As<double>());
            points.push_back(static_cast<std::uint32_t>(boundary.Positions.size()) + minted.Intern(p.As<float>()));
        }
        // At a pinched point, the vertex of the corner this piece has there: a
        // piece keeps at least one of the edges that met at it.
        if (!pinched.empty())
        {
            const auto at = [&](std::uint32_t a, std::uint32_t b) {
                return a < boundary.Positions.size() && boundary.Positions[a] == boundary.Positions[b];
            };
            for (std::size_t i = 0; i < points.size(); ++i)
                for (const PinchedCorner& corner : pinched)
                    if (at(points[i], corner.Vertex)
                        && (at(points[(i + points.size() - 1) % points.size()], corner.Before)
                            || at(points[(i + 1) % points.size()], corner.After)))
                    {
                        points[i] = corner.Vertex;
                        break;
                    }
        }
        region.Pieces.push_back(std::move(points));
    }
    return region;
}

SolidFaceVertices::SolidFaceVertices(const SolidTriangles& boundary, const PointPool<Vec3d>& minted,
                                     const BrushMesh& source, BrushMesh& out)
    : Boundary_(boundary), Minted_(minted), Source_(source), Out_(out),
      BoundaryVertex_(boundary.Positions.size(), kBrushNoElement)
{
    for (std::uint32_t v = 0; v < source.Vertices.size(); ++v)
        SourceAt_.emplace(PositionKey(source.Vertices[v].Position), v);
}

std::uint32_t SolidFaceVertices::Vertex(std::uint32_t point)
{
    if (point < Boundary_.Positions.size())
    {
        if (BoundaryVertex_[point] != kBrushNoElement)
            return BoundaryVertex_[point];
        const Vec3d position = Boundary_.Positions[point].As<float>();
        BoundaryVertex_[point] = static_cast<std::uint32_t>(Out_.Vertices.size());
        Out_.Vertices.push_back(BrushVertex{ position });
        const auto known = SourceAt_.find(PositionKey(position));
        SourceOf_.push_back(known != SourceAt_.end() && Source_.Vertices[known->second].Position == position
                                ? known->second
                                : kBrushNoElement);
        return BoundaryVertex_[point];
    }
    const std::size_t m = point - Boundary_.Positions.size();
    if (MintedVertex_.size() < Minted_.Size())
        MintedVertex_.resize(Minted_.Size(), kBrushNoElement);
    if (MintedVertex_[m] == kBrushNoElement)
    {
        MintedVertex_[m] = static_cast<std::uint32_t>(Out_.Vertices.size());
        Out_.Vertices.push_back(BrushVertex{ Minted_.At(static_cast<std::uint32_t>(m)) });
        SourceOf_.push_back(kBrushNoElement);
    }
    return MintedVertex_[m];
}

std::vector<std::uint32_t> SolidFaceVertices::MintedVertices() const
{
    std::vector<std::uint32_t> vertices;
    for (const std::uint32_t vertex : MintedVertex_)
        if (vertex != kBrushNoElement)
            vertices.push_back(vertex);
    return vertices;
}

void CarrySoftEdges(const BrushMesh& source, BrushMesh& out, std::span<const std::uint32_t> faceSource,
                    float tolerance)
{
    for (const std::array<std::uint32_t, 2>& soft : source.SoftEdges)
    {
        const Vec3d a = source.Vertices[soft[0]].Position;
        const Vec3d b = source.Vertices[soft[1]].Position;
        if (a == b)
            continue;
        const auto onEdge = [&](const Vec3d& p) { return SqrDistanceToSegment(p, a, b) <= tolerance * tolerance; };
        for (std::uint32_t f = 0; f < out.Faces.size(); ++f)
        {
            if (f >= faceSource.size() || faceSource[f] == kBrushNoElement)
                continue;
            const std::vector<std::uint32_t>& loop = out.Faces[f].Loop;
            for (std::size_t i = 0; i < loop.size(); ++i)
            {
                const std::uint32_t p = loop[i], q = loop[(i + 1) % loop.size()];
                if (onEdge(out.Vertices[p].Position) && onEdge(out.Vertices[q].Position))
                    BrushSetEdgeSoft(out, p, q, true);
            }
        }
    }
}
