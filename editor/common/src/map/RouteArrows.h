#pragma once

#include "map/BoxMap.h"

// The way every arrow of a map takes between `boxes`. `groups` holds the arrows that join the same two.
[[nodiscard]] std::vector<std::vector<Vec2d>> RouteArrows(const BoxMap& map,
                                                          const std::vector<std::vector<std::size_t>>& groups,
                                                          const std::vector<Rect2d>& boxes);
