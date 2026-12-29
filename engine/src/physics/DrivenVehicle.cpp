#include "DrivenVehicle.h"

#include "PhysicsWorldImpl.h"
#include "SurfaceMaterial.h"
#include "VehicleStateStream.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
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

// Of the edge of a wheel, as a share of the lesser of its radius and half its width: the backend's own default.
constexpr float kRounding = 0.1f;

float RoundingOf(const JPH::WheelSettings& wheel)
{
    return kRounding * std::min(0.5f * wheel.mWidth, wheel.mRadius);
}

// How far a solid wheel stays above the wheel itself at the end of its travel, so that the suspension's stop
// and not the solid wheel takes a hard landing.
constexpr float kOverTheStop = 0.03f;

// The cosine of the steepest a wheel stands on, 55 degrees from level to the car. It is measured by the car
// and not by what falls, so that one drives round a loop. The backend's 80 would have a car that leans 10
// degrees stand on the wall beside it, and a wheel jump on to the corner of what it knocks away.
constexpr float kSteepest = 0.5736f;

// The first thing a wheel comes down on. The side of what it runs into is not one: a cast that starts
// beside that meets it at once, and the wheel would be put up at its mount.
class FirstUnderWheel final : public JPH::CastShapeCollector
{
public:
    // `from` is what the hits' points are measured from.
    FirstUnderWheel(JPH::Vec3Arg down, JPH::RVec3Arg from, const JPH::Body& chassis,
                    const JPH::BodyLockInterface& bodies, const BodyPairFilters& filters)
        : Down(down)
        , From(from)
        , Chassis(chassis)
        , Bodies(bodies)
        , Filters(filters)
    {
    }

    void AddHit(const JPH::ShapeCastResult& hit) override
    {
        const float early = hit.GetEarlyOutFraction();
        if (early >= GetEarlyOutFraction())
            return;
        const JPH::Vec3 normal = -hit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero());
        if (-normal.Dot(Down) < kSteepest || IsPastAnOpening(hit))
            return;
        UpdateEarlyOutFraction(early);
        First = hit;
        Normal = normal;
    }

    std::optional<JPH::ShapeCastResult> First;
    JPH::Vec3 Normal = JPH::Vec3::sZero();

private:
    [[nodiscard]] bool IsPastAnOpening(const JPH::ShapeCastResult& hit) const
    {
        const JPH::Body* body = Bodies.TryGetBody(hit.mBodyID2);
        return body != nullptr && IsMovingAtAnOpening(Chassis, *body)
            && Filters.AreApartAt(FromJph(Chassis.GetID()), FromJph(hit.mBodyID2),
                                  FromJphR(From + hit.mContactPointOn2));
    }

    JPH::Vec3 Down;
    JPH::RVec3 From;
    const JPH::Body& Chassis;
    const JPH::BodyLockInterface& Bodies;
    const BodyPairFilters& Filters;
};

// As VehicleCollisionTesterCastCylinder, which stands a wheel on anything however steep.
class WheelCast final : public JPH::VehicleCollisionTesterCastCylinder
{
public:
    explicit WheelCast(const BodyPairFilters& filters)
        : VehicleCollisionTesterCastCylinder(JPH::cObjectLayerInvalid)
        , Filters(filters)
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

        JPH::CylinderShape cylinder(0.5f * settings.mWidth, settings.mRadius, RoundingOf(settings));
        cylinder.SetEmbedded();
        JPH::RMat44 start = vehicle.GetWheelWorldTransform(wheel, JPH::Vec3::sAxisY(), JPH::Vec3::sAxisX());
        start.SetTranslation(origin);
        const JPH::RShapeCast cast(&cylinder, JPH::Vec3::sOne(), start, direction * longest);

        JPH::ShapeCastSettings how;
        how.mUseShrunkenShapeAndConvexRadius = true;
        how.mReturnDeepestPoint = true;
        FirstUnderWheel under(direction, start.GetTranslation(), chassis, system.GetBodyLockInterfaceNoLock(), Filters);
        system.GetNarrowPhaseQueryNoLock().CastShape(cast, how, start.GetTranslation(), under,
                                                     system.GetDefaultBroadPhaseLayerFilter(layer),
                                                     system.GetDefaultLayerFilter(layer), MetByChassis(chassis));
        if (!under.First)
            return false;

        const JPH::ShapeCastResult& hit = *under.First;
        body = system.GetBodyLockInterfaceNoLock().TryGetBody(hit.mBodyID2);
        part = hit.mSubShapeID2;
        contact = start.GetTranslation() + hit.mContactPointOn2;
        normal = under.Normal;
        length = longest * hit.mFraction;
        return true;
    }

private:
    const BodyPairFilters& Filters;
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

DrivenVehicle::DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings,
                             const BodyPairFilters& filters, const BodyGravity& gravities)
    : JPH::VehicleConstraint(chassis, settings)
    , Gravities(gravities)
    , Drives(WheelDrive{ static_cast<JPH::WheeledVehicleController*>(GetController()) })
    , Bare(chassis.GetShape())
    , MaxLean(settings.mMaxPitchRollAngle)
{
    PrepareStep(filters);
}

DrivenVehicle::DrivenVehicle(JPH::Body& chassis, const JPH::VehicleConstraintSettings& settings,
                             const BodyPairFilters& filters, const BodyGravity& gravities,
                             const TrackSteering& steering)
    : JPH::VehicleConstraint(chassis, settings)
    , Gravities(gravities)
    , Drives(TrackDrive{ static_cast<JPH::TrackedVehicleController*>(GetController()), steering })
    , Bare(chassis.GetShape())
    , MaxLean(settings.mMaxPitchRollAngle)
{
    PrepareStep(filters);
}

void DrivenVehicle::PrepareStep(const BodyPairFilters& filters)
{
    SetVehicleCollisionTester(new WheelCast(filters));
    SetCombineFriction([](JPH::uint, float& along, float& across, const JPH::Body& ground, const JPH::SubShapeID& part) {
        const float friction = SurfaceAt(ground, part).Friction;
        along = std::sqrt(along * friction);
        across = std::sqrt(across * friction);
    });
    // Anything else staggers the casts by body id, which differs between two worlds.
    SetNumStepsBetweenCollisionTestActive(1);
    SetNumStepsBetweenCollisionTestInactive(1);
    SetPreStepCallback([this](JPH::VehicleConstraint&, const JPH::PhysicsStepListenerContext&) {
        LimitLean();
        LendGravity();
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

void DrivenVehicle::LimitLean()
{
    const bool falls = Gravities.AccelerationOf(*GetVehicleBody()) != JPH::Vec3::sZero();
    SetMaxPitchRollAngle(falls ? MaxLean : JPH::JPH_PI);
}

void DrivenVehicle::LendGravity()
{
    const JPH::Vec3 falling = Gravities.AccelerationOf(*GetVehicleBody());
    FactorBeforeLending = GetVehicleBody()->GetMotionProperties()->GetGravityFactor();
    const bool fallsTheWorldsWay = FactorBeforeLending > 0.0f;
    if (!fallsTheWorldsWay && falling != JPH::Vec3::sZero())
        OverrideGravity(falling);
}

void DrivenVehicle::TakeBackGravity()
{
    if (!IsGravityOverridden())
        return;
    JPH::Body& chassis = *GetVehicleBody();
    if (chassis.IsActive())
        chassis.AddForce(-GetGravityOverride() / chassis.GetMotionProperties()->GetInverseMass());
    ResetGravityOverride(); // which also sets the scale to one
    chassis.GetMotionProperties()->SetGravityFactor(FactorBeforeLending);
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

// A wheel has no body, and a cast down its suspension stops it at nothing beside it.
JPH::ShapeRefC DrivenVehicle::ShapeWithWheels() const
{
    const JPH::Quat axleAcross = JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), 0.5f * JPH::JPH_PI);
    JPH::StaticCompoundShapeSettings parts;
    parts.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), Bare);
    for (const JPH::Wheel* wheel : GetWheels())
    {
        const JPH::WheelSettings& settings = *wheel->GetSettings();
        const JPH::Vec3 axle = settings.mPosition
            + (settings.mSuspensionMinLength - kOverTheStop) * settings.mSuspensionDirection;
        parts.AddShape(axle, axleAcross,
                       new JPH::CylinderShape(0.5f * settings.mWidth, settings.mRadius, RoundingOf(settings)));
    }
    const JPH::ShapeRefC whole = parts.Create().Get();
    return new JPH::OffsetCenterOfMassShape(whole, Bare->GetCenterOfMass() - whole->GetCenterOfMass());
}

JPH::AABox DrivenVehicle::WheelReach() const
{
    JPH::AABox reach;
    for (const JPH::Wheel* wheel : GetWheels())
    {
        const JPH::WheelSettings& settings = *wheel->GetSettings();
        const JPH::Vec3 lowest = settings.mPosition + settings.mSuspensionMaxLength * settings.mSuspensionDirection;
        reach.Encapsulate(JPH::AABox(lowest, std::max(settings.mRadius, 0.5f * settings.mWidth)));
    }
    return reach;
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
