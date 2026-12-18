#include <physics/LevelGeometry.h>

#include <attributes/AttributeSet.h>
#include <ecs/World.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/RigidBody.h>

#include <array>

namespace
{
// How far short of the target a hit still counts as beyond it: a target on a wall
// is backed by that wall.
constexpr float kBeyondMargin = 0.3f;
}

bool IsLevelGeometry(const World& world, EntityId entity)
{
    if (!world.IsAlive(entity))
        return true;
    if (world.HasComponent<AttributeSet>(entity)
        || (world.IsRegistered<CharacterMoverLink>() && world.HasComponent<CharacterMoverLink>(entity)))
        return false;
    const RigidBody* body = world.IsRegistered<RigidBody>() ? world.TryGet<RigidBody>(entity) : nullptr;
    return body == nullptr || body->Motion == BodyMotion::Static;
}

bool LevelBacksShot(const World& world, const PhysicsQueries& physics, EntityId shooter, const Vec3d& from,
                    const Vec3d& direction, float distance, float reach)
{
    const std::array<EntityId, 1> ignored{ shooter };
    const PhysicsQueryFilter filter{
        .IncludeTriggers = false, .IgnoreEntities = ignored, .IncludeCharacters = false, .Collision = kShotQuery
    };
    const RaycastHit hit = physics.Raycast(from, direction, reach, filter);
    return hit.Hit && hit.Distance >= distance - kBeyondMargin && IsLevelGeometry(world, hit.Entity);
}
