#pragma once

#include <ecs/EntityId.h>

#include <vector>

class World;

// The seat `occupant` is in; none when it sits nowhere or the seat is not here.
[[nodiscard]] EntityId SeatOf(const World& world, EntityId occupant);
// Who sits in `seat`, or none.
[[nodiscard]] EntityId OccupantOf(const World& world, EntityId seat);
// Everyone who sits in a seat fixed to `host`.
[[nodiscard]] std::vector<EntityId> OccupantsOn(const World& world, EntityId host);
// What a seat is fixed to: the nearest solid collider from the seat up, or none.
[[nodiscard]] EntityId HostOf(const World& world, EntityId seat);
// The dynamic body that carries `seat` along as it falls, or none for a seat in a room or on a lift.
[[nodiscard]] EntityId FallingBodyUnder(const World& world, EntityId seat);
// `target` itself when it is a seat, or every seat fixed to it.
[[nodiscard]] std::vector<EntityId> SeatsOn(const World& world, EntityId target);
