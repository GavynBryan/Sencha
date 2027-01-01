#pragma once

#include <world/serialization/IComponentSerializer.h>

#include <memory>

// {"closed": true, "knots": [{"position": [0, 0, 0], "arrive": [0, 0, 1], "leave": [0, 0, -1], "roll": 90}]}.
// A handle or a roll of nothing is left out.
[[nodiscard]] std::unique_ptr<IComponentSerializer> MakeSplineSerializer();
