#pragma once

#include "workspaces/facets/TimelineFacet.h"

#include <math/Vec.h>

#include <cstddef>
#include <span>
#include <vector>

// The most a plot holds, however long its clock runs: the lowest and highest sample of each column.
inline constexpr std::size_t kPlotColumns = 96;

// Samples in order of time as a line across a box from `start` to `end`, in shares of the box: down from the
// highest sample to the lowest, with zero always among them.
[[nodiscard]] std::vector<Vec2d> PlotLine(std::span<const TimelineSample> samples, double start, double end);
