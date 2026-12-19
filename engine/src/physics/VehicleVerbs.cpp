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
} // namespace

VerbRefusal<VehicleFlipRefusal> VehicleOperations::FlipUpright(EntityId vehicle)
{
    const PhysicsBodyLink* link = Entities->TryGetIfRegistered<PhysicsBodyLink>(vehicle);
    if (link == nullptr || !Vehicles->Read(vehicle))
        return VehicleFlipRefusal::NotMade;
    const Gravity gravity = GravityOf(*Entities);
    const float falls = gravity.Strength * Physics->GetGravityScale(link->Body);
    if (!(falls > 0.0f))
        return VehicleFlipRefusal::Weightless;

    const Quatf rotation = Physics->GetBodyTransform(link->Body).Rotation;
    const Vec3d axis = UprightAxis(rotation, gravity.Up);
    const Quatf toLocal = rotation.Inverse();
    const Aabb3d bounds = Physics->GetLocalBounds(link->Body);
    // High enough to turn about its middle without touching what it lies on.
    const Vec3d half = bounds.HalfExtent();
    const Vec3d along = toLocal.RotateVector(axis);
    const Vec3d onAxis(half.X * along.X, half.Y * along.Y, half.Z * along.Z);
    const float around = std::sqrt(half.SqrMagnitude() - onAxis.SqrMagnitude());
    const float lies = BoxSupportInterval(bounds, bounds.Center(), toLocal.RotateVector(gravity.Up)).Far;
    constexpr float kClearance = 0.2f;
    const float rise = std::max(around - lies, 0.0f) + kClearance;
    const float speed = std::sqrt(2.0f * falls * rise);
    // Upright while it still falls, and its wheels stop what is left of the turn.
    const float turning = speed * (1.0f + std::sqrt(0.5f)) / falls;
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
    return ToDegrees(LeanOf(Physics->GetBodyTransform(link->Body).Rotation, GravityOf(*Entities).Up));
}
