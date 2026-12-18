#pragma once

// Internal Jolt-side header. What a vehicle's next step takes from its last is mostly private to
// the backend, which hands it out and takes it back only as a stream of its own.

#include <physics/VehicleTypes.h>

class DrivenVehicle;

[[nodiscard]] SavedVehicleState ReadState(const DrivenVehicle& vehicle);
// Leaves its controls and what its wheels last touched as they are.
void WriteState(DrivenVehicle& vehicle, SavedVehicleState state);
// Whether the numbers are ones this vehicle could have: a gear it has, and times no longer than it takes.
[[nodiscard]] bool CouldBeOf(const DrivenVehicle& vehicle, const SavedVehicleState& state);
