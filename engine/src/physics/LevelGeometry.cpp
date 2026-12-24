#include <physics/LevelGeometry.h>

#include <attributes/AttributeSet.h>
#include <ecs/World.h>
#include <physics/PhysicsQueries.h>

#include <array>

namespace
{
// How far short of the target a hit still counts as beyond it: a target on a wall
// is backed by that wall.
constexpr float kBeyondMargin = 0.3f;
}

bool StruckLevel(const World& world, const RaycastHit& hit)
{
    if (!hit.Hit)
        return false;
    return !world.IsAlive(hit.Entity) || (hit.OnStaticBody && !world.HasComponent<AttributeSet>(hit.Entity));
}

bool LevelBacksShot(const World& world, const PhysicsQueries& physics, EntityId shooter, const Vec3d& from,
                    const Vec3d& direction, float distance, float reach)
{
    const std::array<EntityId, 1> ignored{ shooter };
    const PhysicsQueryFilter filter{
        .IncludeTriggers = false, .IgnoreEntities = ignored, .IncludeCharacters = false, .Collision = kShotQuery
    };
    const RaycastHit hit = physics.Raycast(from, direction, reach, filter);
    return hit.Distance >= distance - kBeyondMargin && StruckLevel(world, hit);
}
