#pragma once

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
    float SmallestCell = 0.0f;
};

// Halves cells until each holds no surface, or one flat wall from side to side, or is
// `smallestCell` across. Stops a size earlier rather than pass `maxCells`.
[[nodiscard]] DividedCells DivideAroundSurfaces(std::span<const Triangle3d> surfaces, const Aabb3d& zone,
                                                float smallestCell, std::uint32_t maxCells, JobSystem* jobs);
