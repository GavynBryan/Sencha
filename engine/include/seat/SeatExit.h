#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <optional>

class CharacterMoverPool;
class World;

// Where the middle of `occupant` goes as it gets out of `seat`: the seat's own exit, or the nearest side of
// what the seat is fixed to, or on top of it. None where no one of them has room.
[[nodiscard]] std::optional<Vec3d> ExitFrom(const World& world, CharacterMoverPool& movers, EntityId occupant,
                                            EntityId seat);
