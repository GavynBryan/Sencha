#include <carry/CarryHold.h>

#include <carry/BodyCarry.h>
#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float kLowestPitch = ToRadians(-45.0f);
constexpr float kHighestPitch = ToRadians(70.0f);

// Of the force limit, what turning may use: the rest brings back a body that is off its arc.
constexpr float kSwingShare = 0.8f;
// Of that, what holds a body on the arc at full speed. Speeding up is across it, so the two add as the
// sides of a right angle.
constexpr float kInwardShare = 0.8f;
constexpr float kAlongShare = 0.6f;

// What keeps the limits finite for a force without end, a body without weight and one held at the aim.
constexpr float kLeastLoad = 1e-3f;   // kilogram metres
constexpr float kMostTurning = 1e6f; // radians per second squared

// Turns `angle` at most as far as is left to go, and never faster than it can stop in that.
void TurnToward(float& angle, float& rate, float left, const SwingLimits& limits, float dt)
{
    const float distance = std::abs(left);
    const float toward = std::copysign(1.0f, left);
    const float gained = limits.Acceleration * dt;
    const float most = std::min({ distance / dt, std::sqrt(2.0f * limits.Acceleration * distance), limits.Speed,
                                  rate * toward + gained });
    // Already turning away: it slows before it turns back.
    rate = toward * std::max(most, std::min(rate * toward + gained, 0.0f));
    angle += rate * dt;
}
} // namespace

float CarrierYaw(const World& world, EntityId carrier)
{
    if (const LookOrientation* look = world.TryGetIfRegistered<LookOrientation>(carrier))
        return look->Yaw;
    const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(carrier);
    return placed != nullptr ? YawAboutWorldUp(placed->Value.Rotation) : 0.0f;
}

CarryHeading CarryHeadingOf(const World& world, EntityId carrier, const Aim& aim)
{
    return { CarrierYaw(world, carrier),
             std::clamp(std::asin(std::clamp(aim.Direction.Y, -1.0f, 1.0f)), kLowestPitch, kHighestPitch) };
}

BodyTransform CarryTarget(const BodyCarry& carry, const Vec3d& origin, const CarryHeading& heading,
                          const Aabb3d& localBounds)
{
    const Vec3d direction =
        Quatf::FromPitchYawRoll(heading.Pitch, heading.Yaw, 0.0f).RotateVector(Vec3d::Forward());
    const Quatf rotation = (Quatf::FromAxisAngle(Vec3d::Up(), heading.Yaw) * carry.Turn).Normalized();
    const float halfDepth =
        BoxSupportInterval(localBounds, localBounds.Center(), rotation.Inverse().RotateVector(direction)).Far;
    return { origin + direction * (carry.Distance + halfDepth), rotation };
}

SwingLimits SwingLimitsOf(float force, float mass, float arm)
{
    const float most = std::min(kSwingShare * force / std::max(mass * arm, kLeastLoad), kMostTurning);
    return { std::sqrt(kInwardShare * most), kAlongShare * most };
}

void CarrySwing::Follow(const CarryHeading& wanted, const SwingLimits& round, const SwingLimits& upDown, float dt)
{
    TurnToward(Heading.Yaw, Rate.Yaw, std::remainder(wanted.Yaw - Heading.Yaw, 2.0f * std::numbers::pi_v<float>),
               round, dt);
    TurnToward(Heading.Pitch, Rate.Pitch, wanted.Pitch - Heading.Pitch, upDown, dt);
}

EntityId CarriedBy(const World& world, EntityId carrier)
{
    const BodyCarry* carry = world.TryGetIfRegistered<BodyCarry>(carrier);
    const EntityId body = carry != nullptr ? ResolvePersistableRef(world, carry->Body) : EntityId{};
    return world.IsAlive(body) ? body : EntityId{};
}

EntityId CarrierOf(const World& world, EntityId body)
{
    EntityId carrier{};
    if (!world.IsRegistered<BodyCarry>() || !world.IsAlive(body))
        return carrier;
    world.ForEachComponent<BodyCarry>([&](EntityId entity, const BodyCarry& carry) {
        if (ResolvePersistableRef(world, carry.Body) == body)
            carrier = entity;
    });
    return carrier;
}
