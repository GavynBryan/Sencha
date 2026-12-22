#include "AcousticAirGraph.h"

#include <assets/cook/ProbeBake.h>
#include <core/containers/UnionFind.h>
#include <jobs/ForEachIndex.h>

#include <algorithm>
#include <array>
#include <iterator>

namespace
{
    constexpr std::uint32_t kCellsPerJob = 32;

    // Directions a point looks in to learn whether it is inside something solid, and
    // the share of them that must see the inside of a surface first.
    constexpr std::uint32_t kLooks = 16;
    constexpr float kInsideShare = 0.4f;

    // Where along each axis a touched cell is sampled. Uneven, so walls set on a round
    // grid do not lie along the samples.
    constexpr std::array<float, 2> kSampleAt = { 0.21f, 0.74f };
    constexpr std::uint32_t kSamples = 8;

    bool InsideSolid(const Vec3d& position, const TriangleBvh& geometry, std::span<const Vec3d> looks, float farthest)
    {
        const auto inside = std::ranges::count_if(looks, [&](const Vec3d& direction)
        {
            TriangleBvhHit hit;
            return geometry.FirstHit(position, direction, farthest, hit) && hit.LeavesSolid;
        });
        return static_cast<float>(inside) >= kInsideShare * static_cast<float>(looks.size());
    }

    float VolumeOf(const Aabb3d& bounds)
    {
        const Vec3d size = bounds.Size();
        return size.X * size.Y * size.Z;
    }

    // One point for each part of the cell whose samples can see one another.
    std::vector<AirPoint> PointsOfTouchedCell(const Aabb3d& bounds, const TriangleBvh& geometry)
    {
        std::array<Vec3d, kSamples> samples;
        for (std::uint32_t i = 0; i < kSamples; ++i)
        {
            const Vec3d size = bounds.Size();
            samples[i] = bounds.Min + Vec3d(size.X * kSampleAt[i & 1u], size.Y * kSampleAt[(i >> 1u) & 1u],
                                            size.Z * kSampleAt[i >> 2u]);
        }
        UnionFind parts(kSamples);
        for (std::uint32_t a = 0; a < kSamples; ++a)
            for (std::uint32_t b = a + 1; b < kSamples; ++b)
                if (parts.Find(a) != parts.Find(b) && !geometry.SegmentOccluded(samples[a], samples[b]))
                    parts.Join(a, b);

        std::vector<AirPoint> points;
        for (std::uint32_t part = 0; part < kSamples; ++part)
        {
            std::vector<Vec3d> members;
            Vec3d sum;
            for (std::uint32_t i = part; i < kSamples; ++i)
                if (parts.Find(i) == part)
                {
                    members.push_back(samples[i]);
                    sum += samples[i];
                }
            if (members.empty())
                continue;
            const Vec3d middle = sum / static_cast<float>(members.size());
            const float share = static_cast<float>(members.size()) / static_cast<float>(kSamples);
            points.push_back({ .Position = *std::ranges::min_element(members, {}, [&](const Vec3d& member)
                                                                     { return Vec3d::SqrDistance(member, middle); }),
                               .Volume = VolumeOf(bounds) * share,
                               .Share = share });
        }
        return points;
    }

    std::vector<AirPoint> AirPointsOfCell(const DividedCells& divided, std::uint32_t cell, const TriangleBvh& geometry,
                                          std::span<const Vec3d> looks)
    {
        std::vector<AirPoint> points;
        const AcousticLattice& lattice = divided.Cells.Lattice;
        const AcousticCellKind kind = divided.Cells.Cells[cell].Kind();
        const Aabb3d bounds = lattice.BoundsOf(divided.Cubes[cell]);
        if (kind == AcousticCellKind::Clear)
            points.push_back({ .Position = bounds.Center(), .Volume = VolumeOf(bounds), .Share = 1.0f });
        if (kind == AcousticCellKind::Touched)
            points = PointsOfTouchedCell(bounds, geometry);

        const float farthest = lattice.Zone.Size().Magnitude();
        std::erase_if(points, [&](const AirPoint& point)
                      { return InsideSolid(point.Position, geometry, looks, farthest); });
        for (AirPoint& point : points)
        {
            point.Cell = cell;
            point.Clearance = geometry.DistanceToNearest(point.Position, farthest);
        }
        return points;
    }

    bool SeesAcross(const DividedCells& divided, const TriangleBvh& geometry, const AirPoint& a, const AirPoint& b)
    {
        const auto clear = [&](const AirPoint& point)
        { return divided.Cells.Cells[point.Cell].Kind() == AcousticCellKind::Clear; };
        if (clear(a) && clear(b))
            return true;
        // All of a clear cell is one place, so the nearest part of it speaks for it.
        const AcousticLattice& lattice = divided.Cells.Lattice;
        const Vec3d from = clear(a) ? lattice.NearestAirIn(divided.Cubes[a.Cell], b.Position) : a.Position;
        const Vec3d to = clear(b) ? lattice.NearestAirIn(divided.Cubes[b.Cell], a.Position) : b.Position;
        return !geometry.SegmentOccluded(from, to);
    }

    float SharedFaceArea(const Aabb3d& a, const Aabb3d& b, int axis)
    {
        const int u = (axis + 1) % 3;
        const int v = (axis + 2) % 3;
        return (std::min(a.Max[u], b.Max[u]) - std::max(a.Min[u], b.Min[u]))
             * (std::min(a.Max[v], b.Max[v]) - std::max(a.Min[v], b.Min[v]));
    }

    // Joins across the cell's faces, each face left to the smaller of the two cells that share it.
    void AppendJoinsOfCell(const DividedCells& divided, const TriangleBvh& geometry, const AirGraph& graph,
                           std::uint32_t cell, std::vector<AirJoin>& joins)
    {
        if (graph.FirstOfCell[cell] == graph.FirstOfCell[cell + 1])
            return;
        const AcousticLattice& lattice = divided.Cells.Lattice;
        const Aabb3d bounds = lattice.BoundsOf(divided.Cubes[cell]);
        const Aabb3d past = lattice.ReachPast(divided.Cubes[cell]);
        for (int side = 0; side < 6; ++side)
        {
            const int axis = side / 2;
            const bool ahead = side % 2 != 0;
            Vec3d beyond = bounds.Center();
            beyond[axis] = ahead ? past.Max[axis] : past.Min[axis];
            const AcousticCellPlace next = divided.Cells.Find(beyond);
            const std::uint32_t level = divided.Cubes[cell].Level;
            if (next.Cell.Kind() == AcousticCellKind::Closed || next.Cube.Level < level
                || (next.Cube.Level == level && !ahead))
                continue;
            const float face = SharedFaceArea(bounds, lattice.BoundsOf(next.Cube), axis);
            for (std::uint32_t a = graph.FirstOfCell[cell]; a < graph.FirstOfCell[cell + 1]; ++a)
                for (std::uint32_t b = graph.FirstOfCell[next.Index]; b < graph.FirstOfCell[next.Index + 1]; ++b)
                    if (SeesAcross(divided, geometry, graph.Points[a], graph.Points[b]))
                        joins.push_back({ std::min(a, b), std::max(a, b),
                                          face * std::min(graph.Points[a].Share, graph.Points[b].Share) });
        }
    }

    void IndexNeighbours(AirGraph& graph)
    {
        graph.FirstNeighbour.assign(graph.Points.size() + 1, 0);
        for (const AirJoin& join : graph.Joins)
        {
            ++graph.FirstNeighbour[join.A + 1];
            ++graph.FirstNeighbour[join.B + 1];
        }
        for (std::size_t i = 1; i < graph.FirstNeighbour.size(); ++i)
            graph.FirstNeighbour[i] += graph.FirstNeighbour[i - 1];
        std::vector<std::uint32_t> next(graph.FirstNeighbour.begin(), graph.FirstNeighbour.end() - 1);
        graph.Neighbours.resize(graph.Joins.size() * 2);
        for (const AirJoin& join : graph.Joins)
        {
            graph.Neighbours[next[join.A]++] = { join.B, join.Area };
            graph.Neighbours[next[join.B]++] = { join.A, join.Area };
        }
    }
}

AirGraph BuildAirGraph(const DividedCells& cells, const TriangleBvh& geometry, JobSystem* jobs)
{
    const auto cellCount = static_cast<std::uint32_t>(cells.Cubes.size());
    const std::vector<Vec3d> looks = BuildProbeRayTable(kLooks);

    std::vector<std::vector<AirPoint>> pointsOfCell(cellCount);
    ForEachIndex(jobs, cellCount, kCellsPerJob, [&](std::uint32_t cell)
                 { pointsOfCell[cell] = AirPointsOfCell(cells, cell, geometry, looks); });
    AirGraph graph;
    graph.FirstOfCell.reserve(cellCount + 1);
    for (const std::vector<AirPoint>& points : pointsOfCell)
    {
        graph.FirstOfCell.push_back(static_cast<std::uint32_t>(graph.Points.size()));
        graph.Points.insert(graph.Points.end(), points.begin(), points.end());
    }
    graph.FirstOfCell.push_back(static_cast<std::uint32_t>(graph.Points.size()));

    std::vector<std::vector<AirJoin>> joinsOfCell(cellCount);
    ForEachIndex(jobs, cellCount, kCellsPerJob, [&](std::uint32_t cell)
                 { AppendJoinsOfCell(cells, geometry, graph, cell, joinsOfCell[cell]); });
    for (const std::vector<AirJoin>& joins : joinsOfCell)
        graph.Joins.insert(graph.Joins.end(), joins.begin(), joins.end());
    std::ranges::sort(graph.Joins, {}, [](const AirJoin& join) { return std::pair(join.A, join.B); });
    IndexNeighbours(graph);
    return graph;
}
