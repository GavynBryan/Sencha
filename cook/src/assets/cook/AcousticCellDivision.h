#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Triangle3d.h>
#include <spatial/acoustic/AcousticCells.h>

#include <cstdint>
#include <span>
#include <vector>

class JobSystem;

// A zone cut into cells. No cell has a node or air points yet, so a clear or touched cell's value is 0.
struct DividedCells
{
    AcousticCells Cells;
    std::vector<AcousticCube> Cubes;  // one for each of Cells.Cells
    std::vector<std::vector<std::uint32_t>> SurfacesIn;  // the same, and none but a touched cell has any
    float SmallestCell = 0.0f;
};

// Halves cells until each holds no surface, or one flat wall from side to side, or is
// `smallestCell` across. Those a parting goes through are halved to the smallest. Stops a size earlier rather
// than pass `maxCells`.
[[nodiscard]] DividedCells DivideAroundSurfaces(std::span<const Triangle3d> surfaces,
                                                std::span<const ApertureFrame> partings, const Aabb3d& zone,
                                                float smallestCell, std::uint32_t maxCells, JobSystem* jobs);
