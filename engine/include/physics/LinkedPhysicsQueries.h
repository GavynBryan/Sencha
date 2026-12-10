#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <optional>
#include <span>

class LocalCollisionSets;

// The world link a query passed through for one hop (docs/zone/links.md, "Queries
// through a link"). Points and normals past it are in the space it leads to.
struct LinkPassage
{
    LinkId Id{};
    EntityId Link{};
    DockSide Entered = DockSide::A;
    // Along the query, to where it entered the aperture.
    float Distance = 0.0f;
    Transform3f Mapping = Transform3f::Identity();
    // Where it left the other aperture, and the direction it carried on in.
    Vec3d Exit = Vec3d::Zero();
    Vec3d ExitDirection = Vec3d::Forward();
};

// Distance counts the whole path, both sides of a passage.
struct LinkedRaycastHit
{
    RaycastHit Hit;
    // Set when the ray passed a link before its hit, or before its end on a miss.
    std::optional<LinkPassage> Through;
};

// Fraction counts the whole path, both sides of a passage.
struct LinkedSweepHit
{
    ShapeSweepHit Hit;
    std::optional<LinkPassage> Through;
};

// The query up to the first aperture it enters as a traveller, then again from
// the other aperture with the length left: one hop, a swept shape crossing by its
// centre. With `sets`, each leg meets its aperture's local collision set within
// reach, and a link whose sets are not built is not passed. With no link in the
// way it is the plain query.
[[nodiscard]] LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                                   const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection, float maxDistance,
                                                   const PhysicsQueryFilter& filter);

[[nodiscard]] LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                                    const LocalCollisionSets* sets, const CollisionShape& shape, const Vec3d& origin,
                                                    const Quatf& rotation, const Vec3d& unitDirection,
                                                    float maxDistance, const PhysicsQueryFilter& filter);
