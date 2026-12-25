#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/LinkPath.h>
#include <physics/LinkedPhysicsQueries.h>
#include <world/GravityFrame.h>

#include <span>

class LocalCollisionSets;
class World;

// Metres from its owner within which an origin is taken to be held by them, and so past whatever opening lies between:
// as far as what they hold is drawn through one. Farther off it is a place somebody chose, and stays as given.
inline constexpr float kOwnersReach = kStraddlingRootReach;

// Where what somebody fires or aims sets out, on the side of a link its origin really is.
struct RayStart
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    // The way its owner falls, as each opening it starts past leaves it.
    GravityFrame Frame{};
    // The openings between its owner and where it starts, as entered from their side. None where it starts on it.
    LinkPath Past{};

    // Whether it starts past that opening and no other.
    [[nodiscard]] bool IsPast(const LocalCollisionKey& opening) const
    {
        const std::span<const LocalCollisionKey> hops = Past.Hops();
        return hops.size() == 1 && hops.front() == opening;
    }
};

// Follows the straight line from the middle of `owner` to `origin` through the links on the way: docs/zone/links.md,
// "Which side a shot starts on". `origin` and `direction` are given in the space `owner` stands in, so what one caller
// has carried must not be handed to another that asks. With `sets`, a link whose sets are not built is solid.
[[nodiscard]] RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin,
                                         const Vec3d& direction, const LocalCollisionSets* sets);

// RaycastThroughLinks from where RayStartFromOwner has it set out. `Through` is the last opening between `owner` and
// what was hit, at distance zero when the ray started past it; none for a hit on their own side.
[[nodiscard]] LinkedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                                const LocalCollisionSets* sets, const Vec3d& origin,
                                                const Vec3d& unitDirection, float maxDistance,
                                                const PhysicsQueryFilter& filter);
