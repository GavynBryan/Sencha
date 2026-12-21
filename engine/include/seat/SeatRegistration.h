#pragma once

#include <seat/Seat.h>
#include <world/ComponentRegistrar.h>

class EngineSchedule;
class PhysicsStepSystem;
class SeatSystem;

using SeatComponents = ComponentSet<Seat, SeatOccupancy>;

inline void RegisterSeatComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<SeatComponents>();
}

// After the abilities, responses and movement it is ordered with are registered.
SeatSystem& RegisterSeatSystem(EngineSchedule& schedule, PhysicsStepSystem& physics);
