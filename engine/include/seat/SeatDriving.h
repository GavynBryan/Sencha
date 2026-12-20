#pragma once

#include <input/InputAction.h>
#include <physics/components/VehicleControls.h>

struct InputActionView;

// The actions that drive a vehicle, as a world resource. A game adds it to let whoever is in a driving seat
// drive; without it nobody does.
struct VehicleInputActions
{
    InputActionId Drive;     // across is the steering, along is the throttle
    InputActionId Handbrake; // held
};

// What a tick's actions ask of a vehicle. The server and a client that predicts its own driving both use it.
[[nodiscard]] VehicleControls VehicleControlsFrom(const InputActionView& input, const VehicleInputActions& actions);
