#include "AcousticAirGraph.h"

#include <assets/cook/ProbeBake.h>
#include <core/containers/UnionFind.h>
#include <jobs/ForEachIndex.h>
#include <math/PositionSpacing.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>

namespace
{
    constexpr std::uint32_t kCellsPerJob = 32;

    // Directions a point looks in to learn whether it is inside something solid.
    constexpr std::uint32_t kLooks = 16;
    // How many come out of something solid for each that does not, from inside a mesh with a hole in it.
    // Behind a sheet that stands among other things fewer do.
    constexpr std::uint32_t kInsideForEachOutside = 4;

    // Where along each axis a touched cell is sampled. Uneven, so walls set on a round
    // grid do not lie along the samples.
    constexpr std::array<float, 2> kSampleAt = { 0.21f, 0.74f };
    constexpr std::uint32_t kSamples = 8;

    // Metres of air beside a surface too thin to sample, and the most of its cell such a layer
    // is taken for when none of the samples is in it.
    constexpr float kThinnestAir = 2e-3f;
    constexpr float kMostOfCell = 1.0f / static_cast<float>(kSamples);

    // Surfaces this close along a line are at one place, as a share of the line.
    constexpr double kOnePlace = 1e-6;

    enum class Look : std::uint8_t
    {
        MeetsNothing,
        ComesOutOfSolid,  // leaves something it never went into
        StaysInAir,
    };

    Look LookAlong(const Vec3d& from, const Vec3d& to, const TriangleBvh& geometry,
                   std::vector<TriangleBvhCrossing>& crossings)
    {
        crossings.clear();
        geometry.AppendCrossings(from, to, crossings);
        int leftWithoutEntering = 0;
        for (std::size_t i = 0; i < crossings.size();)
        {
            for (const double place = crossings[i].T; i < crossings.size() && crossings[i].T <= place + kOnePlace; ++i)
                leftWithoutEntering += crossings[i].Backface ? 1 : -1;
            if (leftWithoutEntering > 0)
                return Look::ComesOutOfSolid;
        }
        return crossings.empty() ? Look::MeetsNothing : Look::StaysInAir;
    }

    // Under ground that has no underside counts as inside: every surface around is seen from its back.
    bool InsideSolid(const Vec3d& position, const TriangleBvh& geometry, std::span<const Vec3d> looks, float farthest)
    {
        std::vector<TriangleBvhCrossing> crossings;
        std::uint32_t inside = 0;
        std::uint32_t outside = 0;
        for (const Vec3d& direction : looks)
        {
            const Look look = LookAlong(position, position + direction * farthest, geometry, crossings);
            inside += look == Look::ComesOutOfSolid ? 1u : 0u;
            outside += look == Look::StaysInAir ? 1u : 0u;
            if (outside * (kInsideForEachOutside + 1) > looks.size())
                return false;
        }
        return inside > 0 && inside >= outside * kInsideForEachOutside;
    }

    float VolumeOf(const Aabb3d& bounds)
    {
        const Vec3d size = bounds.Size();
        return size.X * size.Y * size.Z;
    }

    struct AirSample
    {
        Vec3d Position;
        float Share = 0.0f;  // of the cell; for a layer of air beside a surface, a guess
    };

    // How far a line from inside the box runs before it leaves.
    float DistanceToLeave(const Aabb3d& bounds, const Vec3d& from, const Vec3d& direction)
    {
        float nearest = std::numeric_limits<float>::max();
        for (int axis = 0; axis < 3; ++axis)
            if (direction[axis] != 0.0f)
            {
                const float face = direction[axis] > 0.0f ? bounds.Max[axis] : bounds.Min[axis];
                nearest = std::min(nearest, (face - from[axis]) / direction[axis]);
            }
        return std::max(nearest, 0.0f);
    }

    // The middle of what lies on each side of a surface, where nothing sampled yet sees it. A surface
    // anywhere in a large cell parts it, and the thinner side may hold none of the even samples.
    void AppendSamplesBeside(const Triangle3d& surface, const Aabb3d& bounds, const TriangleBvh& geometry,
                             std::vector<AirSample>& samples)
    {
        const std::array<Vec3d, 3> whole = { surface.V0, surface.V1, surface.V2 };
        const std::vector<Vec3d> inside = ClipConvexPolygon(whole, bounds);
        const Vec3d areaNormal = AreaNormalOf(inside);
        const float area = areaNormal.Magnitude();
        if (inside.size() < 3 || area <= 0.0f)
            return;
        const Vec3d centre = std::accumulate(inside.begin(), inside.end(), Vec3d()) / static_cast<float>(inside.size());
        const float rounding = PositionSpacing(centre) * 4.0f;
        for (const Vec3d& away : { areaNormal / area, -areaNormal / area })
        {
            const float room = DistanceToLeave(bounds, centre, away);
            TriangleBvhHit hit;
            const float air = geometry.FirstHit(centre, away, room, hit, rounding) ? static_cast<float>(hit.T) : room;
            if (air < std::max(kThinnestAir, rounding * 2.0f))
                continue;
            const Vec3d middle = centre + away * (air * 0.5f);
            if (std::ranges::none_of(samples, [&](const AirSample& sample)
                                     { return !geometry.AirSegmentOccluded(middle, sample.Position); }))
                samples.push_back({ middle, std::min(air / (room + DistanceToLeave(bounds, centre, -away)), kMostOfCell) });
        }
    }

    std::vector<AirSample> SamplesOfTouchedCell(const Aabb3d& bounds, std::span<const std::uint32_t> surfaces,
                                                const TriangleBvh& geometry)
    {
        std::vector<AirSample> samples;
        const Vec3d size = bounds.Size();
        for (std::uint32_t i = 0; i < kSamples; ++i)
            samples.push_back({ bounds.Min + Vec3d(size.X * kSampleAt[i & 1u], size.Y * kSampleAt[(i >> 1u) & 1u],
                                                   size.Z * kSampleAt[i >> 2u]),
                                1.0f / static_cast<float>(kSamples) });
        for (const std::uint32_t surface : surfaces)
            AppendSamplesBeside(geometry.Triangles()[surface], bounds, geometry, samples);
        return samples;
    }

    // One point for samples that see one another, at the one nearest their middle.
    AirPoint PointFor(std::span<const AirSample> part, const Aabb3d& bounds, const TriangleBvh& geometry)
    {
        const Vec3d sum = std::accumulate(part.begin(), part.end(), Vec3d(), [](const Vec3d& before, const AirSample& sample)
                                          { return before + sample.Position; });
        const Vec3d middle = sum / static_cast<float>(part.size());
        AirPoint point;
        point.Position = std::ranges::min_element(part, {}, [&](const AirSample& sample)
                                                  { return Vec3d::SqrDistance(sample.Position, middle); })->Position;
        for (const AirSample& sample : part)
        {
            point.Share += sample.Share;
            const auto seesIt = [&](const Vec3d& place) { return !geometry.AirSegmentOccluded(place, sample.Position); };
            if (!seesIt(point.Position) && std::ranges::none_of(point.Aside, seesIt))
                point.Aside.push_back(sample.Position);
        }
        point.Share = std::min(point.Share, 1.0f);
        point.Volume = VolumeOf(bounds) * point.Share;
        return point;
    }

    // One point for each part of the cell whose samples can see one another.
    std::vector<AirPoint> PointsOfTouchedCell(const Aabb3d& bounds, std::span<const std::uint32_t> surfaces,
                                              const TriangleBvh& geometry)
    {
        const std::vector<AirSample> samples = SamplesOfTouchedCell(bounds, surfaces, geometry);
        const auto count = static_cast<std::uint32_t>(samples.size());
        UnionFind parts(count);
        for (std::uint32_t a = 0; a < count; ++a)
            for (std::uint32_t b = a + 1; b < count; ++b)
                if (parts.Find(a) != parts.Find(b)
                    && !geometry.AirSegmentOccluded(samples[a].Position, samples[b].Position))
                    parts.Join(a, b);

        std::vector<AirPoint> points;
        std::vector<AirSample> part;
        for (std::uint32_t first = 0; first < count; ++first)
        {
            part.clear();
            for (std::uint32_t i = first; i < count; ++i)
                if (parts.Find(i) == first)
                    part.push_back(samples[i]);
            if (!part.empty())
                points.push_back(PointFor(part, bounds, geometry));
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
            points.push_back({ .Position = bounds.Center(), .Aside = {}, .Volume = VolumeOf(bounds), .Share = 1.0f });
        if (kind == AcousticCellKind::Touched)
            points = PointsOfTouchedCell(bounds, divided.SurfacesIn[cell], geometry);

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

    // Whether anywhere in one point's part of its cell sees anywhere in the other's. All of a clear
    // cell is one place, so the nearest part of it speaks for it.
    bool SeesAcross(const DividedCells& divided, const TriangleBvh& geometry, const AirPoint& a, const AirPoint& b)
    {
        const auto isClear = [&](const AirPoint& point)
        { return divided.Cells.Cells[point.Cell].Kind() == AcousticCellKind::Clear; };
        if (isClear(a) && isClear(b))
            return true;
        const auto nearestTo = [&](const AirPoint& point, const Vec3d& place, const Vec3d& other)
        { return isClear(point) ? divided.Cells.Lattice.NearestAirIn(divided.Cubes[point.Cell], other) : place; };
        const auto sees = [&](const Vec3d& inA, const Vec3d& inB)
        { return !geometry.AirSegmentOccluded(nearestTo(a, inA, inB), nearestTo(b, inB, inA)); };
        const auto anyOfBSees = [&](const Vec3d& inA)
        {
            return sees(inA, b.Position)
                || std::ranges::any_of(b.Aside, [&](const Vec3d& inB) { return sees(inA, inB); });
        };
        return anyOfBSees(a.Position) || std::ranges::any_of(a.Aside, anyOfBSees);
    }

    float SharedFaceArea(const Aabb3d& a, const Aabb3d& b, int axis)
    {
        const int u = (axis + 1) % 3;
        const int v = (axis + 2) % 3;
        return (std::min(a.Max[u], b.Max[u]) - std::max(a.Min[u], b.Min[u]))
             * (std::min(a.Max[v], b.Max[v]) - std::max(a.Min[v], b.Min[v]));
    }

    // The cell across a face of `cell`, `side` being 0 to 5: down then up along x, y and z. Only when
    // joining the two falls to `cell`: to the smaller of them, or of two alike to the one behind.
    std::optional<AcousticCellPlace> CellToJoin(const DividedCells& divided, std::uint32_t cell, int side)
    {
        const int axis = side / 2;
        const bool ahead = side % 2 != 0;
        const AcousticLattice& lattice = divided.Cells.Lattice;
        const AcousticCube& cube = divided.Cubes[cell];
        const Aabb3d past = lattice.ReachPast(cube);
        Vec3d beyond = lattice.BoundsOf(cube).Center();
        beyond[axis] = ahead ? past.Max[axis] : past.Min[axis];
        const AcousticCellPlace across = divided.Cells.Find(beyond);
        const bool joinsFromThere = across.Cube.Level < cube.Level || (across.Cube.Level == cube.Level && !ahead);
        if (across.Index == cell || across.Cell.Kind() == AcousticCellKind::Closed || joinsFromThere)
            return std::nullopt;
        return across;
    }

    void AppendJoinsOfCell(const DividedCells& divided, const TriangleBvh& geometry, const AirGraph& graph,
                           std::uint32_t cell, std::vector<AirJoin>& joins)
    {
        if (graph.FirstOfCell[cell] == graph.FirstOfCell[cell + 1])
            return;
        const Aabb3d bounds = divided.Cells.Lattice.BoundsOf(divided.Cubes[cell]);
        for (int side = 0; side < 6; ++side)
        {
            const std::optional<AcousticCellPlace> across = CellToJoin(divided, cell, side);
            if (!across)
                continue;
            const float face = SharedFaceArea(bounds, divided.Cells.Lattice.BoundsOf(across->Cube), side / 2);
            for (std::uint32_t a = graph.FirstOfCell[cell]; a < graph.FirstOfCell[cell + 1]; ++a)
                for (std::uint32_t b = graph.FirstOfCell[across->Index]; b < graph.FirstOfCell[across->Index + 1]; ++b)
                    if (SeesAcross(divided, geometry, graph.Points[a], graph.Points[b]))
                        joins.push_back({ std::min(a, b), std::max(a, b),
                                          face * std::min(graph.Points[a].Share, graph.Points[b].Share) });
        }
    }

    // A place on the plane itself counts as in front, so that no two sides meet through it.
    bool StandsBetween(const ApertureFrame& parting, const Vec3d& a, const Vec3d& b)
    {
        const float ofA = ApertureSignedDistance(parting, a);
        const float ofB = ApertureSignedDistance(parting, b);
        return (ofA >= 0.0f) != (ofB >= 0.0f)
            && InsideApertureRectangle(parting, ApertureCoordinates(parting, Vec3d::Lerp(a, b, ofA / (ofA - ofB))));
    }

    void PartJoins(AirGraph& graph, std::span<const ApertureFrame> partings)
    {
        for (AirJoin& join : graph.Joins)
        {
            const auto between = std::ranges::find_if(partings, [&](const ApertureFrame& parting)
                { return StandsBetween(parting, graph.Points[join.A].Position, graph.Points[join.B].Position); });
            if (between != partings.end())
                join.Parting = static_cast<std::uint32_t>(between - partings.begin());
        }
    }

    void IndexNeighbours(AirGraph& graph)
    {
        const auto isOpen = [](const AirJoin& join) { return join.Parting == kNoParting; };
        graph.FirstNeighbour.assign(graph.Points.size() + 1, 0);
        for (const AirJoin& join : graph.Joins | std::views::filter(isOpen))
        {
            ++graph.FirstNeighbour[join.A + 1];
            ++graph.FirstNeighbour[join.B + 1];
        }
        for (std::size_t i = 1; i < graph.FirstNeighbour.size(); ++i)
            graph.FirstNeighbour[i] += graph.FirstNeighbour[i - 1];
        std::vector<std::uint32_t> next(graph.FirstNeighbour.begin(), graph.FirstNeighbour.end() - 1);
        graph.Neighbours.resize(graph.FirstNeighbour.back());
        for (const AirJoin& join : graph.Joins | std::views::filter(isOpen))
        {
            graph.Neighbours[next[join.A]++] = { join.B, join.Area };
            graph.Neighbours[next[join.B]++] = { join.A, join.Area };
        }
    }
}

AirGraph BuildAirGraph(const DividedCells& cells, const TriangleBvh& geometry,
                       std::span<const ApertureFrame> partings, JobSystem* jobs)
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
    PartJoins(graph, partings);
    IndexNeighbours(graph);
    return graph;
}
