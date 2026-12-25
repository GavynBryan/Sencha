#pragma once

#include <world/serialization/IComponentSerializer.h>

#include <memory>

// {"graph": "asset://...", "parameters": [{"key": "settle", "value": 2}]}.
[[nodiscard]] std::unique_ptr<IComponentSerializer> MakeLogicGraphSerializer();
