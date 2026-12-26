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
    // Along the query, to where it entered the aperture: never past the hit it leads to. In a ray of RaycastFromOwner
    // that came back through the last opening it started past, this, Exit and ExitDirection are where it came back,
    // and the rest is of the opening before that one.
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
    // Set when the hit is on the far side of a link: the ray passed it first, or touched geometry
    // through its opening. On a miss, when the ray passed a link before its end.
    std::optional<LinkPassage> Through;
    // Always false: a ray has no size to exceed a set's reach. Here so both answers read alike.
    bool BeyondReach = false;
};

// Fraction counts the whole path, both sides of a passage.
struct LinkedSweepHit
{
    ShapeSweepHit Hit;
    // As LinkedRaycastHit::Through.
    std::optional<LinkPassage> Through;
    // The sweep reached an aperture whose sets it could not meet because the shape is larger
    // than LocalCollisionSets::QueryShapeReach; it met the level's geometry there instead.
    bool BeyondReach = false;
};

// The query up to the first aperture it enters as a traveller, then again from
// the other aperture with the length left: one hop, a swept shape crossing by its
// centre. With `sets`, the shape meets an aperture's local collision set wherever it could touch
// the opening, its centre passing or not, and a link whose sets are not built is not passed. With no link in the
// way it is the plain query, whatever `maxDistance` is. `entry` picks the apertures it may
// enter; for any but Travel, a link whose sets are not built is passed too, the level met there.
[[nodiscard]] LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                                   const LocalCollisionSets* sets, const Vec3d& origin,
                                                   const Vec3d& unitDirection, float maxDistance,
                                                   const PhysicsQueryFilter& filter,
                                                   LinkEntry entry = LinkEntry::Travel);

[[nodiscard]] LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                                    const LocalCollisionSets* sets, const CollisionShape& shape,
                                                    const Vec3d& origin, const Quatf& rotation,
                                                    const Vec3d& unitDirection, float maxDistance,
                                                    const PhysicsQueryFilter& filter,
                                                    LinkEntry entry = LinkEntry::Travel);

// The query on from where something that crossed `link` at `entered` now is, in the space it crossed
// into: it meets the exit aperture's set, and those of `links`, where it could touch their openings,
// and passes no further link. A hit on geometry the set carried is reported in the entered aperture's space, with no
// `Through`. Without `sets` it is the plain query.
[[nodiscard]] LinkedRaycastHit RaycastFromLinkExit(const PhysicsQueries& queries,
                                                   std::span<const ResolvedLink> links,
                                                   const ResolvedLink& link, DockSide entered, const LocalCollisionSets* sets,
                                                   const Vec3d& origin, const Vec3d& unitDirection, float maxDistance,
                                                   const PhysicsQueryFilter& filter,
                                                   LinkEntry entry = LinkEntry::Travel);

[[nodiscard]] LinkedSweepHit SweepShapeFromLinkExit(const PhysicsQueries& queries,
                                                    std::span<const ResolvedLink> links,
                                                    const ResolvedLink& link, DockSide entered, const LocalCollisionSets* sets,
                                                    const CollisionShape& shape, const Vec3d& origin,
                                                    const Quatf& rotation, const Vec3d& unitDirection,
                                                    float maxDistance, const PhysicsQueryFilter& filter,
                                                    LinkEntry entry = LinkEntry::Travel);
