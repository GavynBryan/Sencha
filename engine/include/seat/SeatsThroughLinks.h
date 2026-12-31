#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LocalCollisionSets.h>
#include <world/GravityFrame.h>

#include <optional>
#include <vector>

class World;

// One who sits past the opening their vehicle stands in.
struct SeatThroughLink
{
    EntityId Occupant{};
    // The aperture that lies between the middle of the vehicle and the seat, gone in by from the vehicle.
    LocalCollisionKey Entered{};
};

// A World resource, kept by SeatSystem: a vehicle partway through an opening has some of its seats on the far
// side, and who sits in one is there (docs/gameplay/seats.md, "Through a link").
struct SeatsThroughLinks
{
    std::vector<SeatThroughLink> All;
};

// Takes a place in the vehicle `occupant` sits in to where it is for them: identity unless an opening is
// between the vehicle's middle and their seat.
[[nodiscard]] Transform3f VehicleSpaceToOccupant(const World& world, EntityId occupant);
// Which way what `occupant` sits in falls, as it is on their side of that opening. None for a seat that falls with
// nothing.
[[nodiscard]] std::optional<GravityFrame> VehicleGravityToOccupant(const World& world, EntityId occupant);
