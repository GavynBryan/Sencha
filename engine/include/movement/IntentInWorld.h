#pragma once

#include <ecs/EntityId.h>
#include <movement/MovementIntent.h>

class World;
struct GravityFrame;

// MovementIntent::WishDir is measured in the character's gravity frame. This is the same intent with it pointing
// where it does in the world. A frame that keeps world up turns nothing, since the look it was steered by is
// still the world's (docs/deferred.md, "Looking along one's own up").
[[nodiscard]] MovementIntent IntentInWorld(const MovementIntent& intent, const GravityFrame& frame);
[[nodiscard]] MovementIntent IntentInWorld(const World& world, EntityId entity, const MovementIntent& intent);
