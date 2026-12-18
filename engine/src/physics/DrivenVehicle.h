#pragma once

// Internal Jolt-side header, included by PhysicsWorldImpl.h: a vehicle as the backend steps it.

#include <physics/VehicleTypes.h>
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

// Its wheels meet what its chassis does, what falls the other way stands the other way up, and
// throttle against the way it rolls brakes it first.
class DrivenVehicle final : public JPH::VehicleConstraint
{
public:
    JPH_OVERRIDE_NEW_DELETE

    DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings);

    // False when it is driven so already.
    bool Apply(const VehicleControls& controls);

    [[nodiscard]] SavedVehicleState Save() const;
    // False, and nothing is changed, when it could not have been saved of this vehicle.
    bool Restore(SavedVehicleState state);

    [[nodiscard]] float ForwardSpeed() const;
    [[nodiscard]] bool StandsOn(JPH::BodyID body) const;

    [[nodiscard]] const JPH::WheeledVehicleController& Drive() const;

private:
    [[nodiscard]] JPH::WheeledVehicleController& Drive();

    // The backend finds which way is up from the world's gravity alone, or from one it is given and applies
    // itself. A chassis with a gravity scale below zero gives it its own, and takes over again once up is known.
    void LendGravity(const JPH::PhysicsSystem& system);
    void TakeBackGravity();
    void WorkPedals();

    VehicleControls Controls{};
    float LentGravityScale = 0.0f;
};
