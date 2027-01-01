#pragma once

#include <world/serialization/IComponentSerializer.h>

#include <memory>

// {"stops": [{"key": "top", "position": [0, 4, 0], "wait": 2}]}. A prefab's placement can change one by its key.
[[nodiscard]] std::unique_ptr<IComponentSerializer> MakeSplineStopsSerializer();
