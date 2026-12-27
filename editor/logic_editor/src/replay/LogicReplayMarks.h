#pragma once

#include "map/BoxMap.h"
#include "replay/LogicPlayback.h"

#include <functional>
#include <string>

// On a graph's map, what each part of it had done by the moment played to. Every box is given one line, whatever
// there is to say, so that none of them moves as time does. `timeOf` writes a tick.
void MarkPlayedOnMap(BoxMap& map, const LogicPlayback& played, const std::function<std::string(std::uint64_t)>& timeOf);

// The same for one part, by its key on the map.
[[nodiscard]] MapNote DescribePlayedPart(const LogicPlayback& played, std::string_view key,
                                         const std::function<std::string(std::uint64_t)>& timeOf);
