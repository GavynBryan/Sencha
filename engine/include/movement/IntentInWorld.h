#pragma once

#include <ecs/EntityId.h>
#include <movement/MovementIntent.h>

class World;
struct GravityFrame;

// WishDir is in the character's gravity frame. This is the same intent with it in world space. A frame turned only
// about world up is not applied: the look the wish came from is still measured about world up.
[[nodiscard]] MovementIntent IntentInWorld(const MovementIntent& intent, const GravityFrame& frame);
[[nodiscard]] MovementIntent IntentInWorld(const World& world, EntityId entity, const MovementIntent& intent);
