#include <assets/cook/AcousticBake.h>

#include "AcousticAirGraph.h"
#include "AcousticCellDivision.h"
#include "AcousticNodeGrouping.h"
#include "AcousticOpeningMeasure.h"
#include "AcousticPartings.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <limits>
#include <utility>

namespace
{
    void AssertCanBake([[maybe_unused]] const AcousticBakeInput& input, [[maybe_unused]] const AcousticBakeParams& params)
    {
        // Positions are counted in smallest cells, in 32 bits.
        [[maybe_unused]] constexpr float kMostSteps = static_cast<float>(1u << 30u);
        assert(params.SmallestCell > 0.0f && "SmallestCell must be above zero");
        assert((!input.Zone.IsValid() || input.Zone.Size().Magnitude() < params.SmallestCell * kMostSteps)
               && "SmallestCell is too small for the zone");
        assert(params.MaxCells <= AcousticCell::kMaxValue && "MaxCells is more than a cell can index");
        assert(params.MaxNodes <= kMaxAcousticNodes && "MaxNodes is more than a file may hold");
        assert(input.OwnTriangleCount <= input.Geometry.Triangles().size() && "OwnTriangleCount is more than there are");
        assert((input.Materials.empty() || input.Materials.size() == input.OwnTriangleCount)
               && "Materials must name each of the zone's own triangles, or none");
    }

    // The zone's own triangles, and those of its neighbours that lie in it.
    std::vector<Triangle3d> SurfacesToKeep(const AcousticBakeInput& input)
    {
        const std::span<const Triangle3d> all = input.Geometry.Triangles();
        const auto own = all.first(input.OwnTriangleCount);
        std::vector<Triangle3d> kept(own.begin(), own.end());
        std::ranges::copy_if(all.subspan(own.size()), std::back_inserter(kept), [&](const Triangle3d& triangle)
                             { return TriangleMeetsBounds(triangle, input.Zone); });
        return kept;
    }

    // The cells with each clear one's node and each touched one's air points filled in.
    AcousticCells NameCells(const DividedCells& divided, const AirGraph& graph, const AirGrouping& grouping)
    {
        AcousticCells cells = divided.Cells;
        for (std::uint32_t i = 0; i < cells.Cells.size(); ++i)
        {
            AcousticCell& cell = cells.Cells[i];
            const std::uint32_t first = graph.FirstOfCell[i];
            const std::uint32_t last = graph.FirstOfCell[i + 1];
            if (cell.Kind() == AcousticCellKind::Clear)
            {
                const std::uint32_t node = first == last ? kNoAcousticNode : grouping.NodeOfPoint[first];
                cell = node == kNoAcousticNode ? AcousticCell() : AcousticCell(AcousticCellKind::Clear, node);
            }
            if (cell.Kind() != AcousticCellKind::Touched)
                continue;
            cell = AcousticCell(AcousticCellKind::Touched, static_cast<std::uint32_t>(cells.FirstAirPoint.size()));
            cells.FirstAirPoint.push_back(static_cast<std::uint32_t>(cells.AirPoints.size()));
            for (std::uint32_t point = first; point < last; ++point)
            {
                const std::uint32_t node = grouping.NodeOfPoint[point];
                if (node == kNoAcousticNode)
                    continue;
                cells.AirPoints.push_back({ graph.Points[point].Position, node });
                for (const Vec3d& place : graph.Points[point].Aside)
                    cells.AirPoints.push_back({ place, node });
            }
        }
        cells.FirstAirPoint.push_back(static_cast<std::uint32_t>(cells.AirPoints.size()));
        return cells;
    }

    std::vector<AcousticNode> DescribeNodes(const AirGraph& graph, const DividedCells& divided,
                                            const AirGrouping& grouping)
    {
        std::vector<AcousticNode> nodes(grouping.NodeCount, AcousticNode{ Vec3d(), Aabb3d::Empty() });
        std::vector<Vec3dd> weighted(grouping.NodeCount);
        std::vector<double> volume(grouping.NodeCount, 0.0);
        for (std::uint32_t i = 0; i < graph.Points.size(); ++i)
        {
            const std::uint32_t node = grouping.NodeOfPoint[i];
            if (node == kNoAcousticNode)
                continue;
            const AirPoint& point = graph.Points[i];
            nodes[node].Bounds.ExpandToInclude(divided.Cells.Lattice.BoundsOf(divided.Cubes[point.Cell]));
            weighted[node] += point.Position.As<double>() * static_cast<double>(point.Volume);
            volume[node] += static_cast<double>(point.Volume);
        }

        std::vector<float> nearest(grouping.NodeCount, std::numeric_limits<float>::max());
        for (std::uint32_t i = 0; i < graph.Points.size(); ++i)
        {
            const std::uint32_t node = grouping.NodeOfPoint[i];
            if (node == kNoAcousticNode)
                continue;
            const Vec3d middle = (weighted[node] / volume[node]).As<float>();
            const float distance = Vec3d::SqrDistance(graph.Points[i].Position, middle);
            if (distance < nearest[node])
            {
                nearest[node] = distance;
                nodes[node].Centre = graph.Points[i].Position;
            }
        }
        return nodes;
    }

    AcousticBakeResult BakeAround(const AcousticBakeInput& input, std::span<const ApertureFrame> partings,
                                  const AcousticBakeParams& params, JobSystem* jobs)
    {
        const DividedCells divided = DivideAroundSurfaces(input.Geometry.Triangles(), partings, input.Zone,
                                                          params.SmallestCell, params.MaxCells, jobs);
        const AirGraph graph = BuildAirGraph(divided, input.Geometry, partings, jobs);
        const AirGrouping grouping = GroupAirPoints(graph, divided, input.Geometry, jobs);

        AcousticBakeResult result;
        result.NodeCount = grouping.NodeCount;
        result.CellCount = static_cast<std::uint32_t>(divided.Cubes.size());
        result.SmallestCell = divided.SmallestCell;
        if (grouping.NodeCount > params.MaxNodes)
        {
            result.Status = AcousticBakeStatus::TooManyNodes;
            return result;
        }

        AcousticZone& zone = result.Zone;
        zone.OwnSurfaceCount = input.OwnTriangleCount;
        zone.SurfaceMaterials.assign(input.Materials.begin(), input.Materials.end());
        zone.SurfaceMaterials.resize(input.OwnTriangleCount, 0);
        zone.Surfaces.Build(SurfacesToKeep(input));
        zone.Cells = NameCells(divided, graph, grouping);
        zone.Nodes = DescribeNodes(graph, divided, grouping);
        MeasuredOpenings measured = MeasureOpenings(graph, divided, grouping, zone, partings, jobs);
        zone.Openings = std::move(measured.Openings);
        result.GapsLeftOut = measured.GapsLeftOut;
        return result;
    }

    // Whether the partings are what a limit was reached for.
    bool IsWorseThan(const AcousticBakeResult& parted, const AcousticBakeResult& whole)
    {
        return whole.Status == AcousticBakeStatus::Baked
            && (parted.Status != AcousticBakeStatus::Baked || parted.SmallestCell > whole.SmallestCell);
    }
}

AcousticBakeResult BakeAcousticZone(const AcousticBakeInput& input, const AcousticBakeParams& params, JobSystem* jobs)
{
    AssertCanBake(input, params);
    if (!input.Zone.IsValid())
        return {};
    const std::vector<ApertureFrame> partings = FindShutPartings(input.Partings, input.Geometry, params.SmallestCell);
    AcousticBakeResult parted = BakeAround(input, partings, params, jobs);
    const bool atLimit = parted.Status != AcousticBakeStatus::Baked || parted.SmallestCell > params.SmallestCell;
    if (partings.empty() || !atLimit)
        return parted;
    AcousticBakeResult whole = BakeAround(input, {}, params, jobs);
    if (!IsWorseThan(parted, whole))
        return parted;
    whole.PartingsLeftOut = static_cast<std::uint32_t>(partings.size());
    return whole;
}
