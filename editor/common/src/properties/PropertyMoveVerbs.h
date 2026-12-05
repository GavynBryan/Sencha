#pragma once

#include "properties/PropertyNode.h"

#include <cstddef>
#include <string_view>
#include <vector>

// The verbs that move an element of a list one place, named alike in every list.
inline constexpr std::string_view kMoveEarlierVerb = "up";
inline constexpr std::string_view kMoveLaterVerb = "down";

// Earlier unless the element at `index` of `count` is first, later unless it is last.
void AppendMoveVerbs(std::vector<PropertyVerb>& verbs, std::size_t index, std::size_t count);
// -1 for a move earlier, 1 for a move later, 0 for any other verb.
[[nodiscard]] int MoveVerbPlaces(std::string_view verb);
