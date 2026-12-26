#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/LinkPath.h>
#include <physics/LinkedPhysicsQueries.h>
#include <world/GravityFrame.h>

class LocalCollisionSets;
class World;

// Metres. A point this near its owner is taken for something they hold, which can be past an opening they are not.
// Farther off somebody chose the place, and it stays as given: docs/zone/links.md, "Which side a shot starts on".
inline constexpr float kHeldOriginReach = 2.5f;

struct HeldPoint
{
    // On the side of a link where it really is.
    Vec3d Point = Vec3d::Zero();
    // The openings between its owner and it, as entered from the owner's side. None where it is on that side.
    LinkPath Past{};
};

// Where a point is that `owner` holds: follows the straight line to it from the owner's middle through the openings on
// the way. `point` is given in the space the owner stands in, as though no opening lay between. Ask once for a point:
// what comes back is already past them. With `sets`, a link whose sets are not built is solid.
[[nodiscard]] HeldPoint HeldPointFromOwner(const World& world, EntityId owner, const Vec3d& point,
                                           const LocalCollisionSets* sets);

// Where a ray sets out that `owner` fires or aims from a point they hold.
struct RayStart
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    // As HeldPoint::Past.
    LinkPath Past{};
};

// HeldPointFromOwner for `origin`, with `direction` turned by each opening. Ask once for a ray.
[[nodiscard]] RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin,
                                         const Vec3d& direction, const LocalCollisionSets* sets);

// Which way something falls that `owner` lets go of past `openings`: as they do, changed by each link's own rule.
[[nodiscard]] GravityFrame GravityFrameOfOwnerPast(const World& world, EntityId owner, const LinkPath& openings);

// RaycastThroughLinks from where RayStartFromOwner has it set out. `Through` is the last opening between `owner` and
// what was hit, and none for a hit on the owner's side. Its `Distance`, `Exit` and `ExitDirection` are where the ray
// began to run in the space of the hit: at its start, when it started past that opening and met no other.
[[nodiscard]] LinkedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                                const LocalCollisionSets* sets, const Vec3d& origin,
                                                const Vec3d& unitDirection, float maxDistance,
                                                const PhysicsQueryFilter& filter);
