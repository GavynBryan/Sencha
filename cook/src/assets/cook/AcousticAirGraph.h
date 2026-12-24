#pragma once

#include "AcousticCellDivision.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/TriangleBvh.h>

#include <cstdint>
#include <span>
#include <vector>

// A place in a cell's air, standing for the part of the cell it is in.
struct AirPoint
{
    Vec3d Position;
    std::vector<Vec3d> Aside;  // more places in the same part, for what Position cannot see of it
    std::uint32_t Cell = 0;
    float Volume = 0.0f;     // cubic metres it stands for
    float Share = 0.0f;      // of its cell, 0 to 1
    float Clearance = 0.0f;  // metres to the nearest surface
};

inline constexpr std::uint32_t kNoParting = UINT32_MAX;

// Two air points in neighbouring cells with nothing solid between them.
struct AirJoin
{
    std::uint32_t A = 0;
    std::uint32_t B = 0;
    float Area = 0.0f;  // square metres of the face their cells share that is air
    std::uint32_t Parting = kNoParting;  // that stands between them
};

struct AirNeighbour
{
    std::uint32_t Point = 0;
    float Area = 0.0f;
};

struct AirGraph
{
    std::vector<AirPoint> Points;             // in order of cell
    std::vector<std::uint32_t> FirstOfCell;   // per cell, and one past the last
    std::vector<AirJoin> Joins;               // A below B, sorted
    std::vector<AirNeighbour> Neighbours;     // by the joins no parting stands in
    std::vector<std::uint32_t> FirstNeighbour;  // per point, and one past the last

    [[nodiscard]] std::span<const AirNeighbour> NeighboursOf(std::uint32_t point) const
    {
        return std::span(Neighbours).subspan(FirstNeighbour[point], FirstNeighbour[point + 1] - FirstNeighbour[point]);
    }
};

[[nodiscard]] AirGraph BuildAirGraph(const DividedCells& cells, const TriangleBvh& geometry,
                                     std::span<const ApertureFrame> partings, JobSystem* jobs);
