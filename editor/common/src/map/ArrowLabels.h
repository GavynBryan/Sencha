#pragma once

#include "map/BoxMapLayout.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// The labels of the arrows that join the same two boxes, one over another.
struct LabelStack
{
    // By their place in the map.
    std::vector<std::size_t> Arrows;
    Vec2d Size;
};

[[nodiscard]] std::vector<std::string> WrapMapLabel(std::string_view label);
[[nodiscard]] Vec2d MapLabelSize(std::span<const std::string> lines);

// Of the `arrows` that have a label, whose sizes are laid out already.
[[nodiscard]] LabelStack StackLabels(std::span<const std::size_t> arrows, const LaidOutBoxMap& laid);

// Each stack on its arrows, clear of every box and of the stacks before it if there is such a place,
// or of the boxes alone. One whose arrows never run together where it is clear is split between them.
void PlaceLabels(const BoxMap& map, std::span<const LabelStack> stacks, LaidOutBoxMap& laid);
