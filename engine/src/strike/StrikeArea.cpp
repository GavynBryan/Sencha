#include <strike/StrikeArea.h>

#include <ecs/World.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <span>

namespace
{
// Off the surface, so a ray from a point on the ground does not start inside it.
constexpr float kSightLift = 0.02f;

bool InSight(const PhysicsQueries& queries, const PhysicsQueryFilter& filter, const Vec3d& from, EntityId target,
             const Vec3d& at)
{
    const Vec3d delta = at - from;
    const float length = delta.Magnitude();
    if (length <= 1.0e-3f)
        return true;
    const RaycastHit hit = queries.Raycast(from, delta / length, length, filter);
    return !hit.Hit || hit.Entity == target;
}
} // namespace

void FindStruckInArea(const PhysicsWorld& physics, const World& world, const StrikeArea& area,
                      std::vector<EntityId>& reached)
{
    reached.clear();
    if (area.Radius <= 0.0f)
        return;
    const bool ignoresInstigator = area.Instigator.IsValid() && !area.StrikesInstigator;
    const PhysicsQueryFilter filter{ .IncludeTriggers = false,
                                     .IgnoreEntities = std::span(&area.Instigator, ignoresInstigator ? 1u : 0u),
                                     .IncludeCharacters = area.HitsCharacters,
                                     .Collision = kShotQuery };
    const PhysicsQueries queries(physics);
    queries.OverlapShape(CollisionShape::MakeSphere(area.Radius), area.Point, Quatf::Identity(), reached, filter);
    const Vec3d from = area.Point + area.Normal * kSightLift;
    std::erase_if(reached, [&](EntityId target) {
        const WorldTransform* pose = world.IsAlive(target) ? world.TryGet<WorldTransform>(target) : nullptr;
        return pose == nullptr || (area.NeedsSight && !InSight(queries, filter, from, target, pose->Value.Position));
    });
}
