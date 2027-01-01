#pragma once

#include <ecs/EntityId.h>

class World;

// The entity drawn in `body`'s place on this machine; none when it has no
// BodyStandIn or that entity has ended.
[[nodiscard]] EntityId BodyStandInOf(const World& world, EntityId body);
