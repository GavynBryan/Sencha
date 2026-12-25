#pragma once

#include "document/WorldMap.h"
#include "map/MapDrawing.h"

#include <optional>
#include <string>

// `map` over `ground`, titled `title`, with the plate of `hot` lit: a plate for each zone with its
// state, the docks and links between them, and the camera.
[[nodiscard]] MapDrawing DrawWorldMap(const WorldMap& map, const Rect2d& ground, float pixelScale, std::string title,
                                      std::optional<ZoneId> hot);
