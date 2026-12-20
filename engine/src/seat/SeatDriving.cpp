#include <seat/SeatDriving.h>

#include <input/InputActionState.h>

VehicleControls VehicleControlsFrom(const InputActionView& input, const VehicleInputActions& actions)
{
    const Vec2d drive = input.Axis2(actions.Drive);
    return { .Steering = drive.X, .Throttle = drive.Y, .Handbrake = input.Held(actions.Handbrake) ? 1.0f : 0.0f };
}
