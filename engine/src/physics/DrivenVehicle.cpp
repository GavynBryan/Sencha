#include "DrivenVehicle.h"

#include "PhysicsWorldImpl.h"
#include "VehicleStateStream.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>

#include <algorithm>
#include <cmath>

namespace
{
// Every rule that decides which bodies the chassis meets, asked as the step asks them.
class MetByChassis final : public JPH::BodyFilter
{
public:
    explicit MetByChassis(const JPH::Body& chassis)
        : Chassis(chassis)
    {
    }

    bool ShouldCollide(const JPH::BodyID& body) const override { return body != Chassis.GetID(); }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return Chassis.GetCollisionGroup().CanCollide(body.GetCollisionGroup());
    }

private:
    const JPH::Body& Chassis;
};

class WheelCast final : public JPH::VehicleCollisionTesterCastCylinder
{
public:
    WheelCast()
        : VehicleCollisionTesterCastCylinder(JPH::cObjectLayerInvalid)
    {
    }

    // The chassis's layer and rules may change between steps, so they are read for each cast.
    bool Collide(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& vehicle, JPH::uint wheel,
                 JPH::RVec3Arg origin, JPH::Vec3Arg direction, const JPH::BodyID& chassisId, JPH::Body*& body,
                 JPH::SubShapeID& part, JPH::RVec3& contact, JPH::Vec3& normal, float& length) const override
    {
        const JPH::Body& chassis = *vehicle.GetVehicleBody();
        const MetByChassis met(chassis);
        JPH::VehicleCollisionTesterCastCylinder cast(chassis.GetObjectLayer());
        cast.SetBodyFilter(&met);
        return cast.Collide(system, vehicle, wheel, origin, direction, chassisId, body, part, contact, normal, length);
    }
};

float Held(float value, float least, float most)
{
    return std::isfinite(value) ? std::clamp(value, least, most) : 0.0f;
}

VehicleControls InRange(const VehicleControls& controls)
{
    return { .Steering = Held(controls.Steering, -1.0f, 1.0f),
             .Throttle = Held(controls.Throttle, -1.0f, 1.0f),
             .Brake = Held(controls.Brake, 0.0f, 1.0f),
             .Handbrake = Held(controls.Handbrake, 0.0f, 1.0f) };
}

struct Pedals
{
    float Throttle = 0.0f;
    float Brake = 0.0f;
};

// Metres a second under which a vehicle may change the way it goes.
constexpr float kTurnAroundSpeed = 0.1f;

// Once a gear has taken it the way asked for, it goes on driving that way even while a slope rolls it back.
Pedals PedalsFor(const VehicleControls& controls, int gear, float forwardSpeed)
{
    const bool inGear = controls.Throttle * static_cast<float>(gear) > 0.0f;
    const bool rollsAgainst = controls.Throttle * forwardSpeed < 0.0f && std::abs(forwardSpeed) > kTurnAroundSpeed;
    if (rollsAgainst && !inGear)
        return { .Brake = std::max(controls.Brake, std::abs(controls.Throttle)) };
    return { .Throttle = controls.Throttle, .Brake = controls.Brake };
}
} // namespace

DrivenVehicle::DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings)
    : JPH::VehicleConstraint(chassis, settings)
{
    SetVehicleCollisionTester(new WheelCast);
    // Anything else staggers the casts by body id, which differs between two worlds.
    SetNumStepsBetweenCollisionTestActive(1);
    SetNumStepsBetweenCollisionTestInactive(1);
    SetPreStepCallback([this](JPH::VehicleConstraint&, const JPH::PhysicsStepListenerContext& context) {
        LendGravity(*context.mPhysicsSystem);
    });
    SetPostCollideCallback([this](JPH::VehicleConstraint&, const JPH::PhysicsStepListenerContext&) {
        TakeBackGravity();
        WorkPedals();
    });
}

JPH::WheeledVehicleController& DrivenVehicle::Drive()
{
    return static_cast<JPH::WheeledVehicleController&>(*GetController());
}

const JPH::WheeledVehicleController& DrivenVehicle::Drive() const
{
    return static_cast<const JPH::WheeledVehicleController&>(*GetController());
}

bool DrivenVehicle::Apply(const VehicleControls& controls)
{
    const VehicleControls held = InRange(controls);
    if (held == Controls)
        return false;
    Controls = held;
    Drive().SetRightInput(Controls.Steering);
    return true;
}

// Only here is it known how what the wheels stand on moves in this collision step.
void DrivenVehicle::WorkPedals()
{
    const Pedals pedals = PedalsFor(Controls, Drive().GetTransmission().GetCurrentGear(), ForwardSpeed());
    Drive().SetForwardInput(pedals.Throttle);
    Drive().SetBrakeInput(pedals.Brake);
    Drive().SetHandBrakeInput(Controls.Handbrake);
}

void DrivenVehicle::LendGravity(const JPH::PhysicsSystem& system)
{
    LentGravityScale = GetVehicleBody()->GetMotionProperties()->GetGravityFactor();
    if (LentGravityScale < 0.0f)
        OverrideGravity(LentGravityScale * system.GetGravity());
}

void DrivenVehicle::TakeBackGravity()
{
    if (!IsGravityOverridden())
        return;
    JPH::Body& chassis = *GetVehicleBody();
    if (chassis.IsActive())
        chassis.AddForce(-GetGravityOverride() / chassis.GetMotionProperties()->GetInverseMass());
    ResetGravityOverride(); // which also sets the scale to one
    chassis.GetMotionProperties()->SetGravityFactor(LentGravityScale);
}

// Along the way it faces, over what its wheels stand on: a car on a moving deck stands still on it.
float DrivenVehicle::ForwardSpeed() const
{
    JPH::Vec3 ground = JPH::Vec3::sZero();
    float touching = 0.0f;
    for (const JPH::Wheel* wheel : GetWheels())
        if (wheel->HasContact())
        {
            ground += wheel->GetContactPointVelocity();
            touching += 1.0f;
        }
    const JPH::Body& chassis = *GetVehicleBody();
    const JPH::Vec3 over = chassis.GetLinearVelocity() - ground / std::max(touching, 1.0f);
    return over.Dot(chassis.GetRotation() * GetLocalForward());
}

bool DrivenVehicle::StandsOn(JPH::BodyID body) const
{
    return std::ranges::any_of(GetWheels(),
                               [body](const JPH::Wheel* wheel) { return wheel->GetContactBodyID() == body; });
}

SavedVehicleState DrivenVehicle::Save() const
{
    return ReadState(*this);
}

bool DrivenVehicle::Restore(SavedVehicleState state)
{
    if (!CouldBeOf(*this, state))
        return false;
    WriteState(*this, state);
    return true;
}
