#pragma once

#include <ecs/EntityId.h>
#include <movement/MovementIntent.h>

class World;
struct GravityFrame;

// WishDir is in the character's gravity frame. This is the same intent with it in world space.
[[nodiscard]] MovementIntent IntentInWorld(const MovementIntent& intent, const GravityFrame& frame);
[[nodiscard]] MovementIntent IntentInWorld(const World& world, EntityId entity, const MovementIntent& intent);

// The other way, for who steers by a direction in the world, as navigation does.
[[nodiscard]] MovementIntent IntentFromWorld(const World& world, EntityId entity, const MovementIntent& intentInWorld);
