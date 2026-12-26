#include <app/AbilityHeldPoints.h>

#include <zone/OwnedRay.h>

AbilityHeldPointFn FindHeldPointsPastOpenings(const LocalCollisionSets* sets)
{
    return [sets](const World& world, EntityId actor, const Vec3d& point) {
        const HeldPoint held = HeldPointFromOwner(world, actor, point, sets);
        return AbilityHeldPoint{ .Point = held.Point, .GravityFrame = held.GravityFrame };
    };
}
