#pragma once

#include <world/serialization/LentComponentSerializers.h>

class Game;

// The serializers of `module`'s components, in `registry` for as long as the result is held.
[[nodiscard]] LentComponentSerializers LendModuleSerializers(Game& module, ComponentSerializerRegistry& registry);
