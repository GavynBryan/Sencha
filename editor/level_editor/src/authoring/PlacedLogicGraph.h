#pragma once

#include "logic/LogicStepPlace.h"

#include <ecs/EntityId.h>

#include <optional>

class World;
class WorldDocument;

// What the graph an entity runs asks of whoever places it; none without a graph, or while it cannot be read.
[[nodiscard]] std::optional<LogicGraphInterface> PlacedLogicGraphInterface(const WorldDocument& world,
                                                                           const World& components, EntityId entity);
