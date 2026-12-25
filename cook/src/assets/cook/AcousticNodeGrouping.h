#pragma once

#include "AcousticAirGraph.h"

#include <cstdint>
#include <vector>

struct AirGrouping
{
    std::vector<std::uint32_t> NodeOfPoint;  // kNoAcousticNode in a sealed gap too small to stand in
    std::uint32_t NodeCount = 0;
};

// Groups air points into nodes whose parts can broadly see one another.
[[nodiscard]] AirGrouping GroupAirPoints(const AirGraph& graph, const DividedCells& cells,
                                         const TriangleBvh& geometry, JobSystem* jobs);
