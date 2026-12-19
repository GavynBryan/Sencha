#include "DrivenVehicle.h"

#include "PhysicsWorldImpl.h"
#include "VehicleStateStream.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>

#include <algorithm>
#include <cmath>
#include <optional>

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
        return !body.IsSensor() && Chassis.GetCollisionGroup().CanCollide(body.GetCollisionGroup());
    }

private:
    const JPH::Body& Chassis;
};

// The cosine of 80 degrees, where the backend's other wheel casts draw the line.
constexpr float kSteepest = 0.1736f;

// The first thing a wheel comes down on. The side of what it runs into is not one: a cast that starts
// beside that meets it at once, and the wheel would be put up at its mount.
class FirstUnderWheel final : public JPH::CastShapeCollector
{
public:
    explicit FirstUnderWheel(JPH::Vec3Arg down)
        : Down(down)
    {
    }

    void AddHit(const JPH::ShapeCastResult& hit) override
    {
        const float early = hit.GetEarlyOutFraction();
        const bool standsOnIt = hit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero()).Dot(Down) >= kSteepest;
        if (early >= GetEarlyOutFraction() || !standsOnIt)
            return;
        UpdateEarlyOutFraction(early);
        First = hit;
    }

    std::optional<JPH::ShapeCastResult> First;

private:
    JPH::Vec3 Down;
};

// As VehicleCollisionTesterCastCylinder, which stands a wheel on anything however steep.
class WheelCast final : public JPH::VehicleCollisionTesterCastCylinder
{
public:
    WheelCast()
        : VehicleCollisionTesterCastCylinder(JPH::cObjectLayerInvalid)
    {
    }

    // The chassis's layer and rules may change between steps, so they are read for each cast.
    bool Collide(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& vehicle, JPH::uint wheel,
                 JPH::RVec3Arg origin, JPH::Vec3Arg direction, const JPH::BodyID&, JPH::Body*& body,
                 JPH::SubShapeID& part, JPH::RVec3& contact, JPH::Vec3& normal, float& length) const override
    {
        const JPH::Body& chassis = *vehicle.GetVehicleBody();
        const JPH::ObjectLayer layer = chassis.GetObjectLayer();
        const JPH::WheelSettings& settings = *vehicle.GetWheel(wheel)->GetSettings();
        const float longest = settings.mSuspensionMaxLength;

        const float halfWidth = 0.5f * settings.mWidth;
        JPH::CylinderShape cylinder(halfWidth, settings.mRadius, kRounding * std::min(halfWidth, settings.mRadius));
        cylinder.SetEmbedded();
        JPH::RMat44 start = vehicle.GetWheelWorldTransform(wheel, JPH::Vec3::sAxisY(), JPH::Vec3::sAxisX());
        start.SetTranslation(origin);
        const JPH::RShapeCast cast(&cylinder, JPH::Vec3::sOne(), start, direction * longest);

        JPH::ShapeCastSettings how;
        how.mUseShrunkenShapeAndConvexRadius = true;
        how.mReturnDeepestPoint = true;
        FirstUnderWheel under(direction);
        system.GetNarrowPhaseQueryNoLock().CastShape(cast, how, start.GetTranslation(), under,
                                                     system.GetDefaultBroadPhaseLayerFilter(layer),
                                                     system.GetDefaultLayerFilter(layer), MetByChassis(chassis));
        if (!under.First)
            return false;

        const JPH::ShapeCastResult& hit = *under.First;
        body = system.GetBodyLockInterfaceNoLock().TryGetBody(hit.mBodyID2);
        part = hit.mSubShapeID2;
        contact = start.GetTranslation() + hit.mContactPointOn2;
        normal = -hit.mPenetrationAxis.Normalized();
        length = longest * hit.mFraction;
        return true;
    }

private:
    // The backend's own default, of the edge of the cylinder.
    static constexpr float kRounding = 0.1f;
};

float Held(float value, float least, float most)
{
    return std::isnan(value) ? 0.0f : std::clamp(value, least, most);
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

// How a chassis goes over what its wheels stand on, and how it turns to the right.
struct Going
{
    float Forward = 0.0f;
    float Turning = 0.0f;
};

void Work(const WheelDrive& drive, const VehicleControls& controls, const Pedals& pedals, const Going&)
{
    drive.Backend->SetForwardInput(pedals.Throttle);
    drive.Backend->SetBrakeInput(pedals.Brake);
    drive.Backend->SetHandBrakeInput(controls.Handbrake);
}

// Metres a second under which a tracked vehicle that is only steered turns on the spot.
constexpr float kPivotBelow = 1.0f;

// The engine runs the tracks against each other, with less throttle the nearer the turn comes to its speed:
// a chassis spun up as fast as the engine can leaves the spot.
void Pivot(const TrackDrive& drive, float steering, float turning)
{
    const float way = steering > 0.0f ? 1.0f : -1.0f;
    const float missing = std::abs(steering) - way * turning / drive.Steering.PivotSpeed;
    drive.Backend->SetDriverInput(std::clamp(4.0f * missing, 0.0f, 1.0f), way, -way, 0.0f);
}

void Work(const TrackDrive& drive, const VehicleControls& controls, const Pedals& pedals, const Going& going)
{
    const float steering = controls.Steering;
    const float brake = std::max(pedals.Brake, controls.Handbrake);
    if (steering != 0.0f && pedals.Throttle == 0.0f && brake == 0.0f && std::abs(going.Forward) < kPivotBelow)
        return Pivot(drive, steering, going.Turning);
    const float inner = 1.0f - std::abs(steering) * (1.0f - drive.Steering.InnerTrackSpeed);
    drive.Backend->SetDriverInput(pedals.Throttle, steering < 0.0f ? inner : 1.0f, steering > 0.0f ? inner : 1.0f,
                                  brake);
}
} // namespace

DrivenVehicle::DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings)
    : JPH::VehicleConstraint(chassis, settings)
    , Drives(WheelDrive{ static_cast<JPH::WheeledVehicleController*>(GetController()) })
    , MaxLean(settings.mMaxPitchRollAngle)
{
    PrepareStep();
}

DrivenVehicle::DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings,
                             const TrackSteering& steering)
    : JPH::VehicleConstraint(chassis, settings)
    , Drives(TrackDrive{ static_cast<JPH::TrackedVehicleController*>(GetController()), steering })
    , MaxLean(settings.mMaxPitchRollAngle)
{
    PrepareStep();
}

void DrivenVehicle::PrepareStep()
{
    SetVehicleCollisionTester(new WheelCast);
    // Anything else staggers the casts by body id, which differs between two worlds.
    SetNumStepsBetweenCollisionTestActive(1);
    SetNumStepsBetweenCollisionTestInactive(1);
    SetPreStepCallback([this](JPH::VehicleConstraint&, const JPH::PhysicsStepListenerContext& context) {
        LimitLean(*context.mPhysicsSystem);
        LendGravity(*context.mPhysicsSystem);
    });
    SetPostCollideCallback([this](JPH::VehicleConstraint&, const JPH::PhysicsStepListenerContext&) {
        TakeBackGravity();
        WorkPedals();
    });
}

const JPH::VehicleEngine& DrivenVehicle::Engine() const
{
    return std::visit([](const auto& drive) -> const JPH::VehicleEngine& { return drive.Backend->GetEngine(); },
                      Drives);
}

const JPH::VehicleTransmission& DrivenVehicle::Gears() const
{
    return std::visit(
        [](const auto& drive) -> const JPH::VehicleTransmission& { return drive.Backend->GetTransmission(); }, Drives);
}

bool DrivenVehicle::Apply(const VehicleControls& controls)
{
    const VehicleControls held = InRange(controls);
    if (held == Controls)
        return false;
    Controls = held;
    // Before the step casts the wheels, which turn with it. Tracks do not.
    if (const WheelDrive* const wheels = std::get_if<WheelDrive>(&Drives))
        wheels->Backend->SetRightInput(Controls.Steering);
    return true;
}

// Only here is it known how what the wheels stand on moves in this collision step.
void DrivenVehicle::WorkPedals()
{
    const JPH::Body& chassis = *GetVehicleBody();
    const Going going{ .Forward = ForwardSpeed(),
                       .Turning = -chassis.GetAngularVelocity().Dot(chassis.GetRotation() * GetLocalUp()) };
    const Pedals pedals = PedalsFor(Controls, Gears().GetCurrentGear(), going.Forward);
    std::visit([&](const auto& drive) { Work(drive, Controls, pedals, going); }, Drives);
}

void DrivenVehicle::LimitLean(const JPH::PhysicsSystem& system)
{
    const JPH::Vec3 falling = GetVehicleBody()->GetMotionProperties()->GetGravityFactor() * system.GetGravity();
    SetMaxPitchRollAngle(falling == JPH::Vec3::sZero() ? JPH::JPH_PI : MaxLean);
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
