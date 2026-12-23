#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/TriangleBvh.h>
#include <spatial/acoustic/AcousticCells.h>

#include <cstdint>
#include <span>
#include <vector>

// The most nodes one zone may have.
inline constexpr std::uint32_t kMaxAcousticNodes = 8192;

// A region of air whose parts can broadly see one another.
struct AcousticNode
{
    Vec3d Centre;   // in the air, near the middle of it
    Aabb3d Bounds;
};

// Where two nodes meet. Frame.Normal points from NodeA into NodeB, and the
// frame's rectangle holds every part that is open.
struct AcousticOpening
{
    std::uint32_t NodeA = kNoAcousticNode;
    std::uint32_t NodeB = kNoAcousticNode;
    ApertureFrame Frame;
    float Area = 0.0f;   // square metres that are open, at most the rectangle's
    float Depth = 0.0f;  // metres of wall it passes through; 0 where no wall has both faces near
};

// How sound can move through one zone, baked from its geometry and only read.
struct AcousticZone
{
    AcousticCells Cells;
    std::vector<AcousticNode> Nodes;
    std::vector<AcousticOpening> Openings;

    // The zone's own surfaces, then its neighbours' that reach into it. Only its
    // own count toward what a line crosses, so two zones never count one wall twice.
    TriangleBvh Surfaces;
    std::uint32_t OwnSurfaceCount = 0;
    // For each of its own, its place in the list of surface names kept beside the zone.
    std::vector<std::uint8_t> SurfaceMaterials;
};

// What a triangle of Surfaces is made of, `surfaceTags` being what the zone's material numbers mean. No tag when its
// material names no surface, nor for a neighbour's triangle: only that zone knows.
[[nodiscard]] inline GameplayTagId SurfaceTagOf(const AcousticZone& zone, std::span<const GameplayTagId> surfaceTags,
                                                std::uint32_t triangle)
{
    if (triangle >= zone.OwnSurfaceCount)
        return {};
    const std::uint8_t material = zone.SurfaceMaterials[triangle];
    return material < surfaceTags.size() ? surfaceTags[material] : GameplayTagId{};
}

// Calls visit(air point) for the nearest air in the cell at `position` and in each of the cells
// around it: the nodes the position could be in. One point can come twice.
template <typename Visit>
void VisitAirNear(const AcousticZone& zone, const Vec3d& position, const Visit& visit);

// The air nearest `position`, whether or not it can be seen from there: for what is just inside
// something solid. Its node is kNoAcousticNode when there is none within a metre.
[[nodiscard]] AcousticAirPoint FindNearestAir(const AcousticZone& zone, const Vec3d& position);

// The node `position` is in: that of the nearest air it can see. kNoAcousticNode inside something
// solid or outside the zone.
[[nodiscard]] std::uint32_t FindAcousticNode(const AcousticZone& zone, const Vec3d& position);

// The air of one cell nearest `position`. A cell larger than the smallest can reach far, so where its
// air point can see the part of it nearest the position, that part answers.
template <typename Visit>
void VisitAirOfCell(const AcousticZone& zone, const AcousticCellPlace& place, const Vec3d& position, const Visit& visit)
{
    const Vec3d nearest = zone.Cells.Lattice.NearestAirIn(place.Cube, position);
    if (place.Cell.Kind() == AcousticCellKind::Clear)
        visit(AcousticAirPoint{ nearest, place.Cell.Value() });
    for (const AcousticAirPoint& point : zone.Cells.AirPointsOf(place.Cell))
    {
        const bool reaches = place.Cube.Level > 0 && !zone.Surfaces.AirSegmentOccluded(point.Position, nearest);
        visit(reaches ? AcousticAirPoint{ nearest, point.Node } : point);
    }
}

template <typename Visit>
void VisitAirNear(const AcousticZone& zone, const Vec3d& position, const Visit& visit)
{
    const Aabb3d past = zone.Cells.Lattice.ReachPast(zone.Cells.Find(position).Cube);
    const float x[] = { position.X, past.Min.X, past.Max.X };
    const float y[] = { position.Y, past.Min.Y, past.Max.Y };
    const float z[] = { position.Z, past.Min.Z, past.Max.Z };
    constexpr std::uint32_t kHereAndAround = 27;
    for (std::uint32_t i = 0; i < kHereAndAround; ++i)
        VisitAirOfCell(zone, zone.Cells.Find(Vec3d(x[i % 3], y[(i / 3) % 3], z[i / 9])), position, visit);
}
