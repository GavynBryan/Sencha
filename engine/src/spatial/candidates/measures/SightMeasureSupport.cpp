#include "SightMeasureSupport.h"

#include <array>

#include <ecs/World.h>
#include <math/Angle.h>
#include <spatial/sight/SightPlacement.h>
#include <world/transform/TransformComponents.h>

namespace candidate_operation
{
    std::vector<DataFieldSchema> SightFields()
    {
        return { FloatField("half_angle_degrees", "View half-angle (degrees)", 180.0, 0.0),
                 FloatField("range", "Range", std::nullopt, 0.0),
                 FloatField("eye_height", "Eye height", 1.6),
                 FloatField("target_height", "Target height", 1.0) };
    }

    SightArguments ReadSightArguments(const JsonValue& arguments, std::uint8_t slot)
    {
        SightArguments sight;
        sight.Slot = slot;
        sight.HalfAngle = ToRadians(FloatOr(arguments, "half_angle_degrees", 180.0f));
        sight.Range = FloatOr(arguments, "range", std::numeric_limits<float>::infinity());
        sight.EyeHeight = FloatOr(arguments, "eye_height", 1.6f);
        sight.TargetHeight = FloatOr(arguments, "target_height", 1.0f);
        return sight;
    }

    std::optional<SightObserver> ObserverAt(const CandidateRun& run, EntityId entity, const Vec3d& base,
                                            const Vec3d& forward, const SightArguments& sight)
    {
        const World& world = run.Entities();
        if (entity.IsValid() && world.IsRegistered<SightSensor>())
        {
            const SightSensor* sensor = world.TryGet<SightSensor>(entity);
            const WorldTransform* transform = world.TryGet<WorldTransform>(entity);
            if (sensor != nullptr && transform != nullptr)
                return PlaceSightObserver(*sensor, transform->Value);
        }
        return SightObserver{ .Eye = base + kUp * sight.EyeHeight,
                              .Forward = forward,
                              .HalfAngle = sight.HalfAngle,
                              .Range = sight.Range };
    }

    Vec3d TargetAt(const CandidateRun& run, EntityId entity, const Vec3d& base, const SightArguments& sight)
    {
        const World& world = run.Entities();
        if (entity.IsValid() && world.IsRegistered<SightTarget>())
        {
            const SightTarget* target = world.TryGet<SightTarget>(entity);
            const WorldTransform* transform = world.TryGet<WorldTransform>(entity);
            if (target != nullptr && transform != nullptr)
                return PlaceSightTarget(*target, transform->Value);
        }
        return base + kUp * sight.TargetHeight;
    }

    std::optional<SightResult> TestSightCharged(CandidateRun& run,
                                                const SightObserver& observer,
                                                const Vec3d& target,
                                                EntityId targetEntity,
                                                EntityId observerEntity)
    {
        const SightOutcome geometry = TestSightGeometry(observer, target);
        if (geometry != SightOutcome::Seen)
            return SightResult{ .Outcome = geometry };
        if (!run.ChargeRaycast())
            return std::nullopt;
        // The querier asks about places it would stand in, so where it stands
        // now blocks nothing.
        std::array<EntityId, 2> ignore{};
        std::size_t count = 0;
        for (const EntityId entity : { observerEntity, run.Querier() })
            if (entity.IsValid() && entity != targetEntity && (count == 0 || ignore[0] != entity))
                ignore[count++] = entity;
        return TestSight(*run.Physics(), observer, target, targetEntity,
                         PhysicsQueryFilter{ .IgnoreEntities = std::span<const EntityId>(ignore.data(), count),
                                             .Collision = kSightQuery });
    }
}
