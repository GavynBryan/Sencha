#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LinkPath.h>
#include <physics/LinkedPhysicsQueries.h>
#include <world/GravityFrame.h>
#include <zone/CrossingAdmission.h>

#include <cstddef>
#include <optional>

class LocalCollisionSets;
class World;

// Metres. A point this near its owner is taken for something they hold, which can be past an opening they are not.
// Farther off somebody chose the place, and it stays as given: docs/zone/links.md, "Which side a shot starts on".
inline constexpr float kHeldOriginReach = 2.5f;

// A point past more of them stands behind the plane of the next.
inline constexpr std::size_t kMostOpeningsToAHeldPoint = 4;
static_assert(kMostOpeningsToAHeldPoint < LinkPath::MaxHops);

struct HeldPoint
{
    // On the side of a link where it really is.
    Vec3d Point = Vec3d::Zero();
    // The openings between its owner and it, as entered from the owner's side. None where it is on that side.
    LinkPath Past{};
    // Which way something falls that its owner lets go of there: as they do, changed by each opening's own rule.
    ::GravityFrame GravityFrame{};
};

// Where a point is that `owner` holds: follows the straight line to it from the owner's middle through the openings on
// the way. `point` is given in the space the owner stands in, as though no opening lay between. Ask once for a point:
// what comes back is already past them. With `sets`, a link whose sets are not built is solid.
[[nodiscard]] HeldPoint HeldPointFromOwner(const World& world, EntityId owner, const Vec3d& point,
                                           const LocalCollisionSets* sets);

// The end of the last opening of `past`, as it was entered. None where it passes none.
[[nodiscard]] std::optional<CrossingEnd> LastOpeningPassed(const World& world, const LinkPath& past);

// Where something is that `owner` puts into the world, on the side of a link where it really is.
struct PlaceFromOwner
{
    Transform3f Pose = Transform3f::Identity();
    // As HeldPoint's.
    ::GravityFrame GravityFrame{};
    // The one it belongs to: that of its owner, or past an opening the one there. None where no zone answers.
    std::optional<StoragePartitionId> Zone{};
};

// HeldPointFromOwner for something put at `pose`, which each opening on the way turns too.
[[nodiscard]] PlaceFromOwner PlaceFromOwnerAt(const World& world, EntityId owner, const Transform3f& pose,
                                              const LocalCollisionSets* sets);

// Where a ray sets out that `owner` fires or aims from a point they hold.
struct RayStart
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    // As HeldPoint's.
    LinkPath Past{};
    ::GravityFrame GravityFrame{};
};

// A straight part of a ray, in the space it runs through there.
struct OwnedRayStretch
{
    Vec3d From = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    float Length = 0.0f;
    // The link of the last opening between the owner and this. None on the owner's side.
    EntityId PastLink{};
    // As HeldPoint's.
    ::GravityFrame GravityFrame{};

    [[nodiscard]] Vec3d End() const { return From + Direction * Length; }
};

struct OwnedRaycastHit
{
    // `Through` is the last opening between the owner and what was hit, and none for a hit on the owner's side. Its
    // `Distance`, `Exit` and `ExitDirection` are where the ray began to run in the space of the hit: at its start, when
    // it started past that opening and met no other.
    LinkedRaycastHit Ray;
    // From where it started to the opening it went through, or to its end if it went through none.
    OwnedRayStretch First;
    // From that opening to its end.
    std::optional<OwnedRayStretch> Beyond;

    [[nodiscard]] const OwnedRayStretch& Last() const { return Beyond ? *Beyond : First; }
};

// HeldPointFromOwner for `origin`, with `direction` turned by each opening. Ask once for a ray.
[[nodiscard]] RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin,
                                         const Vec3d& direction, const LocalCollisionSets* sets);

// RaycastThroughLinks from where RayStartFromOwner has it set out.
[[nodiscard]] OwnedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                               const LocalCollisionSets* sets, const Vec3d& origin,
                                               const Vec3d& unitDirection, float maxDistance,
                                               const PhysicsQueryFilter& filter);
