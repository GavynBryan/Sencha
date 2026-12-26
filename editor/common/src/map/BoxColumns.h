#pragma once

#include "map/ArrowLabels.h"

// Every box in a column after the first box that leads to it, with room for `labels` between
// them, as docs/editor/boxes-and-arrows.md tells. Where a box was put by hand changes nothing here.
[[nodiscard]] std::vector<Rect2d> PlaceInColumns(const BoxMap& map, std::span<const LabelStack> labels);
