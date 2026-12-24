#pragma once

#include <ecs/EntityId.h>

class World;

// Whether physics moves the entity or anything it hangs from: a character, or a body that is not static. What an
// animation or a script moves counts as still.
[[nodiscard]] bool IsMovedByPhysics(const World& world, EntityId entity);
