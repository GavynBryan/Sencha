#include <logic/PhysicsAuthoredQueries.h>

#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/SimulationTimeline.h>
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

    // Which way is up along `stretch` for `owner`. Zero for nobody.
    Vec3d UpFor(const World& world, EntityId owner, const OwnedRayStretch& stretch)
    {
        return world.IsAlive(owner) ? UpOf(stretch.GravityFrame) : Vec3d::Zero();
    }

    std::optional<PhysicsTraceAnswer> FluidMetAlong(const World& world, const PhysicsQueries& physics, EntityId owner,
                                                    const OwnedRayStretch& stretch)
    {
        const std::optional<FluidSurfaceHit> met =
            FluidSurfaceAlong(world, physics, stretch.From, stretch.Direction, stretch.Length);
        if (!met)
            return std::nullopt;
        return PhysicsTraceAnswer{ .Hit = true,
                                   .Entity = met->Volume,
                                   .Point = stretch.From + stretch.Direction * met->Distance,
                                   .Normal = met->Surface.Normal,
                                   .Link = stretch.PastLink,
                                   .Up = UpFor(world, owner, stretch) };
    }

    std::optional<PhysicsTraceAnswer> FirstFluidMetBy(const World& world, const PhysicsQueries& physics, EntityId owner,
                                                      const OwnedRaycastHit& ray)
    {
        const std::optional<PhysicsTraceAnswer> first = FluidMetAlong(world, physics, owner, ray.First);
        return first || !ray.Beyond ? first : FluidMetAlong(world, physics, owner, *ray.Beyond);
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
    const PhysicsQueryFilter filter{ .IncludeTriggers = triggers == TraceTriggers::All,
                                     .IgnoreEntities = Ignored(ignore),
                                     .Collision = FilterOf(profile) };
    const EntityId owner = OwnerOfPlace(ignore);
    const OwnedRaycastHit traced =
        RaycastFromOwner(Entities, owner, Physics, Sets, origin, direction.Normalized(), range, filter);
    if (triggers == TraceTriggers::Fluids)
        if (const std::optional<PhysicsTraceAnswer> fluid = FirstFluidMetBy(Entities, Physics, owner, traced))
            return fluid;
    const RaycastHit& hit = traced.Ray.Hit;
    const OwnedRayStretch& last = traced.Last();
    return PhysicsTraceAnswer{ .Hit = hit.Hit,
                               .Entity = hit.Entity,
                               .Point = hit.Hit ? hit.Point : last.End(),
                               .Normal = hit.Normal,
                               .Link = hit.Hit ? last.PastLink : EntityId{},
                               .SurfaceKind = hit.SurfaceKind,
                               .Region = hit.Region,
                               .Up = UpFor(Entities, owner, last) };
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

std::optional<float> PhysicsQueryOperations::Speed(EntityId target) const
{
    if (const KinematicState* character = Entities.TryGetIfRegistered<KinematicState>(target))
        return IsSimulatedHere(Entities, target) ? std::optional(character->Velocity.Magnitude()) : std::nullopt;
    const PhysicsBodyLink* link = Entities.TryGetIfRegistered<PhysicsBodyLink>(target);
    return link != nullptr && link->Body.IsValid() ? std::optional(Bodies.GetLinearVelocity(link->Body).Magnitude())
                                                   : std::nullopt;
}
