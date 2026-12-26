#include <logic/PhysicsAuthoredQueries.h>

#include <ecs/World.h>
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
}

CollisionFilter PhysicsQueryOperations::FilterOf(const std::optional<CollisionProfileId>& profile) const
{
    return CollisionProfilesOf(Entities).FilterOr(profile.value_or(CollisionProfileId{}), kAnyQuery);
}

std::optional<PhysicsTraceAnswer> PhysicsQueryOperations::Trace(Vec3d origin, Vec3d direction, float range,
                                                                std::optional<EntityId> ignore,
                                                                std::optional<CollisionProfileId> profile) const
{
    if (direction.SqrMagnitude() == 0.0)
        return std::nullopt;
    const PhysicsQueryFilter filter{ .IncludeTriggers = true,
                                     .IgnoreEntities = Ignored(ignore),
                                     .Collision = FilterOf(profile) };
    const OwnedRaycastHit traced = RaycastFromOwner(Entities, OwnerOfPlace(ignore), Physics, Sets, origin,
                                                    direction.Normalized(), range, filter);
    const RaycastHit& hit = traced.Ray.Hit;
    const std::optional<LinkPassage>& through = traced.Ray.Through;
    return PhysicsTraceAnswer{ .Hit = hit.Hit,
                               .Entity = hit.Entity,
                               .Point = hit.Point,
                               .Normal = hit.Normal,
                               .Link = hit.Hit && through ? through->Link : EntityId{},
                               .SurfaceKind = hit.SurfaceKind,
                               .Region = hit.Region,
                               .Up = hit.Hit && Entities.IsAlive(OwnerOfPlace(ignore)) ? UpOf(traced.GravityFrame)
                                                                                       : Vec3d::Zero() };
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
