#pragma once

// Internal Jolt-side header, included by PhysicsWorldImpl.h: a vehicle as the backend steps it.

#include <physics/VehicleTypes.h>
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Vehicle/TrackedVehicleController.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

#include <variant>

class BodyGravity;
class BodyPairFilters;

// What turns the wheels.
struct WheelDrive
{
    JPH::WheeledVehicleController* Backend;
};

// As in TrackedVehicleDesc.
struct TrackSteering
{
    float InnerTrackSpeed;
    float PivotSpeed;
};

struct TrackDrive
{
    JPH::TrackedVehicleController* Backend;
    TrackSteering Steering;
};

using VehicleDrive = std::variant<WheelDrive, TrackDrive>;

// Its wheels meet what its chassis does, what falls the other way stands the other way up, and
// throttle against the way it rolls brakes it first.
class DrivenVehicle final : public JPH::VehicleConstraint
{
public:
    JPH_OVERRIDE_NEW_DELETE

    // The settings' controller is one for wheels. `filters` and `gravities` outlive it.
    DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings, const BodyPairFilters& filters,
                  const BodyGravity& gravities);
    // And here one for tracks.
    DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings, const BodyPairFilters& filters,
                  const BodyGravity& gravities, const TrackSteering& steering);

    // False when it is driven so already.
    bool Apply(const VehicleControls& controls);

    [[nodiscard]] SavedVehicleState Save() const;
    // False, and nothing is changed, when it could not have been saved of this vehicle.
    bool Restore(SavedVehicleState state);

    [[nodiscard]] float ForwardSpeed() const;
    [[nodiscard]] bool StandsOn(JPH::BodyID body) const;

    // The chassis's own, and that with its wheels, which is solid where they reach. They weigh and balance alike.
    [[nodiscard]] const JPH::Shape* ChassisShape() const { return Bare; }
    [[nodiscard]] JPH::ShapeRefC ShapeWithWheels() const;
    // Around its wheels at the end of their suspension, however they steer, in the chassis's space.
    [[nodiscard]] JPH::AABox WheelReach() const;

    [[nodiscard]] const VehicleDrive& Drive() const { return Drives; }
    [[nodiscard]] const JPH::VehicleEngine& Engine() const;
    [[nodiscard]] const JPH::VehicleTransmission& Gears() const;

private:
    void PrepareStep(const BodyPairFilters& filters);

    // The backend's upright stays as it last was where nothing falls, which no save holds.
    void LimitLean();
    // The backend finds which way is up from the world's gravity alone, or from one it is given and applies
    // itself. A chassis that falls another way than that gives it its own, and takes over again once up is known.
    void LendGravity();
    void TakeBackGravity();
    void WorkPedals();

    const BodyGravity& Gravities;
    VehicleDrive Drives;
    JPH::ShapeRefC Bare;
    VehicleControls Controls{};
    float MaxLean;
    float FactorBeforeLending = 0.0f;
};
