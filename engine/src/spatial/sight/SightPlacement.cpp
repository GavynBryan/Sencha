#include <spatial/sight/SightPlacement.h>

#include <ecs/World.h>
#include <math/IsFinite.h>
#include <world/transform/TransformComponents.h>

#include <cmath>
#include <numbers>

bool IsUsableSightSensor(const SightSensor& sensor)
{
    return std::isfinite(sensor.Range) && sensor.Range > 0.0f
        && std::isfinite(sensor.HalfAngle) && sensor.HalfAngle > 0.0f
        && sensor.HalfAngle <= std::numbers::pi_v<float>
        && IsFinite(sensor.EyeOffset);
}

std::optional<SightObserver> PlaceSightObserver(const SightSensor& sensor, const Transform3f& world)
{
    if (!IsUsableSightSensor(sensor))
        return std::nullopt;
    return SightObserver{ .Eye = world.TransformPoint(sensor.EyeOffset),
                          .Forward = world.Forward(),
                          .HalfAngle = sensor.HalfAngle,
                          .Range = sensor.Range };
}

Vec3d PlaceSightTarget(const SightTarget& target, const Transform3f& world)
{
    return world.TransformPoint(target.SampleOffset);
}

std::optional<Vec3d> SightTargetPointOf(const World& world, EntityId entity)
{
    const SightTarget* target = world.TryGetIfRegistered<SightTarget>(entity);
    const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(entity);
    return target != nullptr && placed != nullptr ? std::optional(PlaceSightTarget(*target, placed->Value)) : std::nullopt;
}
