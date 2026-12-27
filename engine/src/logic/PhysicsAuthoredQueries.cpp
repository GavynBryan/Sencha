#include <logic/PhysicsAuthoredQueries.h>

#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <zone/OwnedRay.h>

#include <algorithm>
#include <span>

namespace
{
    std::span<const EntityId> Ignored(const std::optional<EntityId>& ignore)
    {
        return ignore ? std::span(&*ignore, 1) : std::span<const EntityId>{};
    }

    // Whoever asks passes itself over, so whom a query ignores is taken for the owner of the place it asks from.
    EntityId OwnerOfPlace(const std::optional<EntityId>& ignore) { return ignore.value_or(EntityId{}); }

    // How far a ray got, and the link it passed on its way.
    struct TracedRay
    {
        const RayStart& Start;
        const std::optional<LinkPassage>& Through;
        float Length = 0.0f;

        [[nodiscard]] float NearLength() const { return Through ? Through->Distance : Length; }
        [[nodiscard]] Vec3d End() const
        {
            return Through ? Through->Exit + Through->ExitDirection * (Length - Through->Distance)
                           : Start.Origin + Start.Direction * Length;
        }
    };

    PhysicsTraceAnswer AnswerAt(const FluidSurfaceHit& met, const Vec3d& origin, const Vec3d& direction, EntityId link)
    {
        return { .Hit = true, .Entity = met.Volume, .Point = origin + direction * met.Distance,
                 .Normal = met.Surface.Normal, .Link = link };
    }

    std::optional<PhysicsTraceAnswer> FluidMetBy(const World& world, const PhysicsQueries& physics, const TracedRay& ray)
    {
        const RayStart& start = ray.Start;
        if (const auto met = FluidSurfaceAlong(world, physics, start.Origin, start.Direction, ray.NearLength()))
            return AnswerAt(*met, start.Origin, start.Direction, {});
        if (!ray.Through)
            return std::nullopt;
        const LinkPassage& through = *ray.Through;
        const auto met = FluidSurfaceAlong(world, physics, through.Exit, through.ExitDirection,
                                           ray.Length - through.Distance);
        return met ? std::optional(AnswerAt(*met, through.Exit, through.ExitDirection, through.Link)) : std::nullopt;
    }
}

CollisionFilter PhysicsQueryOperations::FilterOf(const std::optional<CollisionProfileId>& profile) const
{
    return CollisionProfilesOf(Entities).FilterOr(profile.value_or(CollisionProfileId{}), kAnyQuery);
}

std::optional<PhysicsTraceAnswer> PhysicsQueryOperations::Trace(Vec3d origin, Vec3d direction, float range,
                                                                std::optional<EntityId> ignore,
                                                                std::optional<CollisionProfileId> profile,
                                                                TraceTriggers triggers) const
{
    if (direction.SqrMagnitude() == 0.0)
        return std::nullopt;
    const Vec3d unitDirection = direction.Normalized();
    const PhysicsQueryFilter filter{ .IncludeTriggers = triggers == TraceTriggers::All,
                                     .IgnoreEntities = Ignored(ignore),
                                     .Collision = FilterOf(profile) };
    const LinkedRaycastHit traced = RaycastFromOwner(Entities, OwnerOfPlace(ignore), Physics, Sets, origin,
                                                     unitDirection, range, filter);
    const RaycastHit& hit = traced.Hit;
    const RayStart start = RayStartFromOwner(Entities, OwnerOfPlace(ignore), origin, unitDirection, Sets);
    const TracedRay ray{ .Start = start, .Through = traced.Through, .Length = hit.Hit ? hit.Distance : range };
    if (triggers == TraceTriggers::Fluids)
        if (const std::optional<PhysicsTraceAnswer> fluid = FluidMetBy(Entities, Physics, ray))
            return fluid;
    return PhysicsTraceAnswer{ .Hit = hit.Hit,
                               .Entity = hit.Entity,
                               .Point = hit.Hit ? hit.Point : ray.End(),
                               .Normal = hit.Normal,
                               .Link = hit.Hit && traced.Through ? traced.Through->Link : EntityId{},
                               .SurfaceKind = hit.SurfaceKind,
                               .Region = hit.Region };
}

std::optional<Vec3d> PhysicsQueryOperations::RayEnd(Vec3d origin, Vec3d direction, float range,
                                                    std::optional<EntityId> ignore,
                                                    std::optional<CollisionProfileId> profile,
                                                    TraceTriggers triggers) const
{
    const std::optional<PhysicsTraceAnswer> traced = Trace(origin, direction, range, ignore, profile, triggers);
    return traced ? std::optional(traced->Point) : std::nullopt;
}

std::vector<EntityId> PhysicsQueryOperations::Overlap(Vec3d position, float radius, std::optional<EntityId> ignore,
                                                      std::optional<CollisionProfileId> profile) const
{
    std::vector<EntityId> entities;
    const PhysicsQueryFilter filter{ .IncludeTriggers = true,
                                     .IgnoreEntities = Ignored(ignore),
                                     .Collision = FilterOf(profile) };
    const Vec3d centre = HeldPointFromOwner(Entities, OwnerOfPlace(ignore), position, Sets).Point;
    Physics.OverlapShape(CollisionShape::MakeSphere(radius), centre, Quatf::Identity(), entities, filter);
    return entities;
}

bool PhysicsQueryOperations::ClearPath(Vec3d from, Vec3d to, float radius, float height,
                                       std::optional<EntityId> ignore,
                                       std::optional<CollisionProfileId> profile) const
{
    const Vec3d delta = to - from;
    const float length = delta.Magnitude();
    if (length < 1.0e-4f)
        return true;
    const PhysicsQueryFilter filter{ .IncludeTriggers = false,
                                     .IgnoreEntities = Ignored(ignore),
                                     .IncludeCharacters = false,
                                     .Collision = FilterOf(profile) };
    const Vec3d direction = delta / length;
    constexpr float kLineEndInset = 0.25f;
    if (radius > 0.0f)
        return !Physics.SweepShape(CollisionShape::MakeCapsule(radius, std::max(height * 0.5f - radius, 0.01f)), from,
                                   Quatf::Identity(), direction, length, filter)
                    .Hit;
    if (length > kLineEndInset)
        return !Physics.Raycast(from, direction, length - kLineEndInset, filter).Hit;
    return true;
}
