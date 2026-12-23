#pragma once

#include "AcousticAirGraph.h"
#include "AcousticNodeGrouping.h"

#include <spatial/acoustic/AcousticZone.h>

#include <cstdint>
#include <span>
#include <vector>

struct MeasuredOpenings
{
    std::vector<AcousticOpening> Openings;  // in order of node pair
    std::uint32_t GapsLeftOut = 0;          // meetings with nothing wide enough to measure
};

// Finds each separate place where two nodes meet and measures it against the walls around it.
// One that a parting makes is in the wall there or, in a longer passage, where the parting stands.
// `zone` holds its cells and surfaces already.
[[nodiscard]] MeasuredOpenings MeasureOpenings(const AirGraph& graph, const DividedCells& cells,
                                               const AirGrouping& grouping, const AcousticZone& zone,
                                               std::span<const ApertureFrame> partings, JobSystem* jobs);
