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

namespace
{
constexpr float kLowestPitch = ToRadians(-45.0f);
constexpr float kHighestPitch = ToRadians(70.0f);
} // namespace

float CarrierYaw(const World& world, EntityId carrier)
{
    if (const LookOrientation* look = world.TryGetIfRegistered<LookOrientation>(carrier))
        return look->Yaw;
    const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(carrier);
    return placed != nullptr ? YawAboutWorldUp(placed->Value.Rotation) : 0.0f;
}

BodyTransform CarryTarget(const BodyCarry& carry, const Aim& aim, float yaw, const Aabb3d& localBounds)
{
    const float pitch =
        std::clamp(std::asin(std::clamp(aim.Direction.Y, -1.0f, 1.0f)), kLowestPitch, kHighestPitch);
    const Vec3d direction = Quatf::FromPitchYawRoll(pitch, yaw, 0.0f).RotateVector(Vec3d::Forward());
    const Quatf rotation = (Quatf::FromAxisAngle(Vec3d::Up(), yaw) * carry.Turn).Normalized();
    const float halfDepth =
        BoxSupportInterval(localBounds, localBounds.Center(), rotation.Inverse().RotateVector(direction)).Far;
    return { aim.Origin + direction * (carry.Distance + halfDepth), rotation };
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
