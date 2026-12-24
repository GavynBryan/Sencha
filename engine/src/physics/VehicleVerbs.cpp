#include <physics/VehicleVerbs.h>

#include <ecs/World.h>
#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/PhysicsWorld.h>
#include <physics/VehicleBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <cmath>

namespace
{
float LeanOf(const Quatf& rotation, const Vec3d& up)
{
    return std::acos(std::clamp(rotation.RotateVector(Vec3d::Up()).Dot(up), -1.0f, 1.0f));
}

// What it turns upright about the shortest way, and its own length where every way is as short.
Vec3d UprightAxis(const Quatf& rotation, const Vec3d& up)
{
    const Vec3d axis = rotation.RotateVector(Vec3d::Up()).Cross(up);
    return axis.Magnitude() > 0.01f ? axis.Normalized() : rotation.RotateVector(Vec3d::Forward());
}

// How far the box reaches from a line through `middle` along a unit `axis`.
float ReachAbout(const Aabb3d& box, const Vec3d& middle, const Vec3d& axis)
{
    float furthest = 0.0f;
    for (const float x : { box.Min.X, box.Max.X })
        for (const float y : { box.Min.Y, box.Max.Y })
            for (const float z : { box.Min.Z, box.Max.Z })
                furthest = std::max(furthest, (Vec3d(x, y, z) - middle).Cross(axis).Magnitude());
    return furthest;
}
} // namespace

VerbRefusal<VehicleFlipRefusal> VehicleOperations::FlipUpright(EntityId vehicle)
{
    const PhysicsBodyLink* link = Entities->TryGetIfRegistered<PhysicsBodyLink>(vehicle);
    if (link == nullptr || !Vehicles->Read(vehicle))
        return VehicleFlipRefusal::NotMade;
    const Gravity gravity = WorldGravityOf(*Entities);
    const float falls = gravity.Strength * Physics->GetGravityScale(link->Body);
    if (!(falls > 0.0f))
        return VehicleFlipRefusal::Weightless;

    const auto [position, rotation] = Physics->GetBodyTransform(link->Body);
    const Vec3d axis = UprightAxis(rotation, gravity.Up);
    const Quatf toLocal = rotation.Inverse();
    const Aabb3d bounds = Physics->GetLocalBounds(link->Body);
    const Vec3d middle = toLocal.RotateVector(Physics->GetMassProperties(link->Body).CenterOfMass - position);
    const float lies = BoxSupportInterval(bounds, middle, toLocal.RotateVector(-gravity.Up)).Far;
    const float stands = BoxSupportInterval(bounds, middle, Vec3d::Down()).Far;
    // High enough to turn about its middle without touching what it lies on.
    constexpr float kClearance = 0.2f;
    const float rise = ReachAbout(bounds, middle, toLocal.RotateVector(axis)) - lies + kClearance;
    const float speed = std::sqrt(2.0f * falls * rise);
    // Upright halfway down to where its wheels are, which stop what is left of the turn.
    const float down = 0.5f * (rise + lies - stands);
    const float turning = speed / falls + std::sqrt(2.0f * down / falls);
    Physics->SetLinearVelocity(link->Body, gravity.Up * speed);
    Physics->SetAngularVelocity(link->Body, axis * (LeanOf(rotation, gravity.Up) / turning));
    return VehicleFlipRefusal::None;
}

std::optional<float> VehicleOperations::Speed(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->ForwardSpeed) : std::nullopt;
}

std::optional<std::int32_t> VehicleOperations::Gear(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->Gear) : std::nullopt;
}

std::optional<float> VehicleOperations::EngineSpeed(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->EngineRpm) : std::nullopt;
}

std::optional<float> VehicleOperations::Lean(EntityId vehicle) const
{
    const PhysicsBodyLink* link = Entities->TryGetIfRegistered<PhysicsBodyLink>(vehicle);
    if (link == nullptr || !Vehicles->Read(vehicle))
        return std::nullopt;
    return ToDegrees(LeanOf(Physics->GetBodyTransform(link->Body).Rotation, WorldGravityOf(*Entities).Up));
}
