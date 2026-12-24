#pragma once

#include <world/serialization/IComponentSerializer.h>

#include <memory>

// {"slots": [{"key": "gate", "entities": ["<id>"]}]}. A copy names its own members, as any PersistableRef does.
[[nodiscard]] std::unique_ptr<IComponentSerializer> MakeEntitySlotsSerializer();
