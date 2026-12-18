#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

// Backend-free. Places are in the chassis's space, as GetBodyTransform gives it: it goes toward its
// Vec3d::Forward() and stands along its Vec3d::Up(). Angles are in radians, engine speeds in turns a
// minute. docs/physics/vehicles.md says how the parts work together.

// The most wheels a vehicle has, so that what is saved of one has a fixed size.
inline constexpr std::size_t kMaxVehicleWheels = 8;

// The spring carries its share of the chassis at `FrequencyHz` whatever the mass; a damping ratio of 1
// settles without overshoot.
struct VehicleSuspension
{
    float MinLength = 0.3f; // metres from the mount to the axle, pushed up as far as it goes
    float MaxLength = 0.5f; // and hanging free
    float FrequencyHz = 1.5f;
    float DampingRatio = 0.5f;
};

struct VehicleWheelMount
{
    Vec3d Position = Vec3d::Zero(); // the top of the suspension, which hangs straight down from it
    float Radius = 0.3f;
    float Width = 0.2f;
    VehicleSuspension Suspension{};
};

// Friction over how far a tyre slips: none at no slip, `Peak` at `PeakSlip`, and `Sliding` from `SlidingSlip` on.
struct TyreGrip
{
    float PeakSlip = 0.0f;
    float Peak = 0.0f;
    float SlidingSlip = 0.0f;
    float Sliding = 0.0f;
};

struct VehicleWheelDesc
{
    VehicleWheelMount Mount{};
    float Inertia = 0.9f;            // kilogram square metres about its axle
    float MaxSteer = 0.0f;           // at full steering; below zero steers the other way
    float MaxBrakeTorque = 1500.0f;  // newton metres
    float MaxHandbrakeTorque = 0.0f; // newton metres
    // Slip is how much faster the tyre turns than the ground passes, as a share of the ground's speed.
    TyreGrip Along{ .PeakSlip = 0.06f, .Peak = 1.2f, .SlidingSlip = 0.2f, .Sliding = 1.0f };
    // Slip is the angle between where the wheel points and where it goes.
    TyreGrip Across{ .PeakSlip = 0.05f, .Peak = 1.2f, .SlidingSlip = 0.35f, .Sliding = 1.0f };
};

// Torque runs from `TorqueAtRest` up to all of `MaxTorque` at `TorquePeak` and down to `TorqueAtMax`,
// each a share: of the torque, and for the peak of `MaxRpm`.
struct VehicleEngineDesc
{
    float MaxTorque = 500.0f; // newton metres
    float MinRpm = 1000.0f;   // idling
    float MaxRpm = 6000.0f;
    float Inertia = 0.5f; // kilogram square metres
    float TorqueAtRest = 0.8f;
    float TorquePeak = 0.66f;
    float TorqueAtMax = 0.8f;
};

// Changes gear by itself. A ratio is turns of the engine to one of what it drives, lowest gear first.
struct VehicleGearsDesc
{
    std::vector<float> Forward{ 2.66f, 1.78f, 1.3f, 1.0f, 0.74f };
    std::vector<float> Reverse{ 2.9f };
    float ShiftUpRpm = 4000.0f;
    float ShiftDownRpm = 2000.0f;
    float ShiftSeconds = 0.5f;  // with no drive
    float ClutchSeconds = 0.3f; // and then until all of it is back
    float RestSeconds = 0.5f;   // and then before the next change
    float ClutchStrength = 10.0f;
};

// Splits its share of the engine's torque between two wheels, or gives one wheel all of it.
struct VehicleDifferentialDesc
{
    std::optional<std::uint32_t> LeftWheel{}; // into WheeledVehicleDesc::Wheels
    std::optional<std::uint32_t> RightWheel{};
    float Ratio = 3.42f; // turns of the gears to one of the wheels
    float RightShare = 0.5f;
    // How many times faster one wheel may turn before the slower is given everything. Infinity never does.
    float MaxSlipRatio = 1.4f;
    float TorqueShare = 1.0f; // against the other differentials'
};

struct WheeledVehicleDesc
{
    PhysicsBodyId Chassis{};
    std::vector<VehicleWheelDesc> Wheels{};
    VehicleEngineDesc Engine{};
    VehicleGearsDesc Gears{};
    std::vector<VehicleDifferentialDesc> Differentials{}; // one at least
    // As VehicleDifferentialDesc::MaxSlipRatio, between differentials.
    float MaxSlipRatio = 1.4f;
    // How far it may lean from upright, which is against what it falls with. Half a turn is no limit.
    float MaxLean = std::numbers::pi_v<float>;
};

// Turns every wheel inside it alike, so that the rims all go at one speed, and is turned by one of them.
struct VehicleTrackDesc
{
    std::vector<VehicleWheelMount> Wheels{};
    std::uint32_t DrivenWheel = 0;   // into Wheels; what follows is as felt at its axle
    float Inertia = 10.0f;           // kilogram square metres, of the track and all its wheels
    float MaxBrakeTorque = 15000.0f; // newton metres
    float Ratio = 6.0f;              // turns of the gears to one of the wheel
    float GripAlong = 4.0f;          // friction, the same at any slip
    float GripAcross = 2.0f;
};

// Steers by running the track on the inside of the turn slower. Steered while it stands with neither
// throttle nor brake, it turns on the spot.
struct TrackedVehicleDesc
{
    PhysicsBodyId Chassis{};
    VehicleTrackDesc Left{};
    VehicleTrackDesc Right{};
    VehicleEngineDesc Engine{ .MinRpm = 500.0f, .MaxRpm = 4000.0f };
    VehicleGearsDesc Gears{ .Forward = { 4.0f, 3.0f, 2.0f, 1.0f },
                            .Reverse = { 4.0f, 3.0f },
                            .ShiftUpRpm = 3500.0f,
                            .ShiftDownRpm = 1000.0f };
    float InnerTrackSpeed = 0.6f; // at full steering, as a share of the outer one's
    float PivotSpeed = 1.0f;      // radians a second on the spot, at full steering
    float MaxLean = std::numbers::pi_v<float>; // as WheeledVehicleDesc::MaxLean
};

// What drives a vehicle for one tick. Held to its range, and zero where it is no number.
struct VehicleControls
{
    float Steering = 0.0f; // from -1, full left, to 1, full right
    float Throttle = 0.0f; // from -1, backward, to 1, forward
    float Brake = 0.0f;    // from 0 to 1
    float Handbrake = 0.0f;

    friend bool operator==(const VehicleControls&, const VehicleControls&) = default;
};

// The impulses are the last collision step's, in newton seconds.
struct SavedVehicleWheel
{
    float Spin = 0.0f; // radians a second, positive rolling forward
    float Angle = 0.0f;
    float SuspensionImpulse = 0.0f;
    float StopImpulse = 0.0f; // of the suspension at its shortest
    float AlongImpulse = 0.0f;
    float AcrossImpulse = 0.0f;

    friend bool operator==(const SavedVehicleWheel&, const SavedVehicleWheel&) = default;
};

// All that the next step takes from the last one, besides the chassis's pose and velocities.
struct SavedVehicleState
{
    float EngineRpm = 0.0f;
    std::int32_t Gear = 0; // below zero in reverse
    float Clutch = 0.0f;   // from 0, open, to 1
    float ShiftSecondsLeft = 0.0f;
    float ClutchSecondsLeft = 0.0f;
    float RestSecondsLeft = 0.0f;
    float ImpulseSeconds = 0.0f; // how long the impulses took; not kept of tracks
    std::array<float, 2> TrackSpins{}; // left and right, each its driven wheel's
    Vec3d LeanAxis = Vec3d::Up();
    float LeanImpulse = 0.0f; // newton metre seconds
    std::array<SavedVehicleWheel, kMaxVehicleWheels> Wheels{};

    friend bool operator==(const SavedVehicleState&, const SavedVehicleState&) = default;
};

struct VehicleWheelReading
{
    // Its centre and turn in the chassis's space. One that points straight ahead and has not rolled is not turned.
    BodyTransform Pose{ Vec3d::Zero(), Quatf::Identity() };
    // What it stands on: no body in the air, and no entity where the body has none.
    PhysicsBodyId Ground{};
    EntityId GroundEntity{};
};

// As the last step left it.
struct VehicleReading
{
    float EngineRpm = 0.0f;
    std::int32_t Gear = 0;     // below zero in reverse
    float ForwardSpeed = 0.0f; // metres a second, over what its wheels stand on
    std::size_t WheelCount = 0; // in the order described, the left track's before the right's
    std::array<VehicleWheelReading, kMaxVehicleWheels> Wheels{};
};
