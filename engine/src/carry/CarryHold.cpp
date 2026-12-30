#include <carry/CarryHold.h>

#include <carry/BodyCarry.h>
#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <math/StoppingSpeed.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <limits>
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
} // namespace

float CarrierYaw(const World& world, EntityId carrier, const GravityFrame& frame)
{
    if (const LookOrientation* look = world.TryGetIfRegistered<LookOrientation>(carrier))
        return look->Yaw;
    const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(carrier);
    return placed != nullptr ? StandingYaw(frame, placed->Value.Rotation) : 0.0f;
}

CarryHeading CarryHeadingOf(const World& world, EntityId carrier, const GravityFrame& frame, const Aim& aim)
{
    const float rise = WorldToFrame(frame, aim.Direction).Y;
    return { CarrierYaw(world, carrier, frame),
             std::clamp(std::asin(std::clamp(rise, -1.0f, 1.0f)), kLowestPitch, kHighestPitch) };
}

BodyTransform CarryTarget(const BodyCarry& carry, const GravityFrame& frame, const Vec3d& origin,
                          const CarryHeading& heading, const Aabb3d& localBounds)
{
    const Vec3d direction = FrameToWorld(
        frame, Quatf::FromPitchYawRoll(heading.Pitch, heading.Yaw, 0.0f).RotateVector(Vec3d::Forward()));
    const Quatf rotation = (StandingRotation(frame, heading.Yaw) * carry.Turn).Normalized();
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
    const float left = std::remainder(wanted.Yaw - Heading.Yaw, 2.0f * std::numbers::pi_v<float>);
    StepToStopAt(Heading.Yaw, Rate.Yaw, Heading.Yaw + left, round.Speed, round.Acceleration, dt);
    StepToStopAt(Heading.Pitch, Rate.Pitch, wanted.Pitch, upDown.Speed, upDown.Acceleration, dt);
}

void CarryOrigin::Follow(const GravityFrame& frame, const Vec3d& wanted, const Vec3d& velocity, float level,
                         float upDown, float dt)
{
    constexpr float kAsFastAsItStops = std::numeric_limits<float>::infinity();
    Place += velocity * dt;
    // From where it is and not from the World's origin, whose distance would be rounded with each turn.
    const Vec3d left = WorldToFrame(frame, wanted - Place);
    Vec3d speed = WorldToFrame(frame, Catching);
    Vec3d gone = Vec3d::Zero();
    StepToStopAt(gone.X, speed.X, left.X, kAsFastAsItStops, level, dt);
    StepToStopAt(gone.Y, speed.Y, left.Y, kAsFastAsItStops, upDown, dt);
    StepToStopAt(gone.Z, speed.Z, left.Z, kAsFastAsItStops, level, dt);
    Catching = FrameToWorld(frame, speed);
    Place += FrameToWorld(frame, gone);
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
