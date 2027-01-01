#pragma once

#include <optional>
#include <span>
#include <vector>

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/CollisionShape.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsTypes.h>

class PhysicsWorld;

//=============================================================================
// PhysicsQueries
//
// The read-only spatial-query surface for gameplay: raycasts, shape sweeps, and
// overlaps over a PhysicsWorld. A lightweight non-owning view, so a system that
// only needs queries depends on this and cannot step the simulation or mutate
// bodies (the responsibility split from PhysicsWorld). Hits report the owning
// EntityId, recovered from the body's user data, not a backend body id.
//=============================================================================

struct RaycastHit
{
    bool Hit = false;
    EntityId Entity;
    float Distance = 0.0f;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    // On a triangle a local collision set carried through its link: Point and
    // Normal are where the set holds it, not where it stands.
    bool Carried = false;
    // The end of a link that the struck part of a body sticks out of, with the body itself on the other side. Point
    // and Normal are where it was struck.
    std::optional<LocalCollisionKey> SticksOutOf{};
    GameplayTagId SurfaceKind{}; // what was struck is made of; none where nothing says
    GameplayTagId Region{};      // of the part struck, on a body made of parts (BodyParts.h)
    bool OnStaticBody = false;   // what was struck never moves
};

struct ShapeSweepHit
{
    bool Hit = false;
    EntityId Entity;
    float Fraction = 1.0f; // 0..1 along the swept displacement
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    bool Carried = false;
    GameplayTagId SurfaceKind{};
    GameplayTagId Region{};
    bool OnStaticBody = false;
};

// What a filtered query passes through. Ignoring the caster keeps a trace from
// inside it from reporting it.
struct PhysicsQueryFilter
{
    bool IncludeTriggers = false;
    std::span<const EntityId> IgnoreEntities{};
    // A character's capsule and a body made of parts, which queries strike and the step does not collide.
    bool IncludeCharacters = true;
    bool IncludeStatic = true;
    StaticCollisionSource StaticCollision{};
    CollisionFilter Collision = kAnyQuery;
};

// Where a ray first enters `shape` standing at `pose`, as a distance along the
// ray, or nullopt when it misses within `maxDistance`. A ray that starts inside
// reports zero. A pure test against one shape: no world, no body.
[[nodiscard]] std::optional<float> RaycastShape(const CollisionShape& shape, const Transform3f& pose,
                                                const Vec3d& origin, const Vec3d& unitDirection, float maxDistance);

// Where a ray enters a shape, and the way the surface faces there, in world space.
struct ShapeRayHit
{
    float Distance = 0.0f;
    Vec3d Normal = Vec3d::Zero();
};

// RaycastShape, and the surface it struck.
[[nodiscard]] std::optional<ShapeRayHit> RaycastShapeSurface(const CollisionShape& shape, const Transform3f& pose,
                                                             const Vec3d& origin, const Vec3d& unitDirection,
                                                             float maxDistance);

class PhysicsQueries
{
public:
    explicit PhysicsQueries(const PhysicsWorld& world)
        : Simulation(&world)
    {
    }

    // Closest body hit by the ray, or { Hit = false } if none within maxDistance.
    [[nodiscard]] RaycastHit Raycast(const Vec3d& origin, const Vec3d& direction, float maxDistance) const;

    // As above, skipping bodies the filter rejects. `unitDirection` must be
    // normalized so Distance is in world units.
    [[nodiscard]] RaycastHit Raycast(const Vec3d& origin,
                                     const Vec3d& unitDirection,
                                     float maxDistance,
                                     const PhysicsQueryFilter& filter) const;

    // How far along the ray it enters that one body, a trigger or not, whatever else is in the way. None when it
    // misses, or the body is not in the world.
    [[nodiscard]] std::optional<float> RaycastBody(PhysicsBodyId body, const Vec3d& origin,
                                                   const Vec3d& unitDirection, float maxDistance) const;

    // Closest body hit while sweeping shape from origin along direction*maxDistance.
    [[nodiscard]] ShapeSweepHit SweepShape(
        const CollisionShape& shape,
        const Vec3d& origin,
        const Quatf& rotation,
        const Vec3d& direction,
        float maxDistance) const;

    // As above, skipping bodies the filter rejects.
    [[nodiscard]] ShapeSweepHit SweepShape(
        const CollisionShape& shape,
        const Vec3d& origin,
        const Quatf& rotation,
        const Vec3d& direction,
        float maxDistance,
        const PhysicsQueryFilter& filter) const;

    // Entities whose bodies overlap shape placed at (position, rotation), each
    // once and in identity order. Cleared before filling.
    void OverlapShape(
        const CollisionShape& shape,
        const Vec3d& position,
        const Quatf& rotation,
        std::vector<EntityId>& out) const;

    // As above, skipping bodies the filter rejects.
    void OverlapShape(
        const CollisionShape& shape,
        const Vec3d& position,
        const Quatf& rotation,
        std::vector<EntityId>& out,
        const PhysicsQueryFilter& filter) const;

    // Entities whose sensors hold `point`, each once and in identity order. Cleared
    // before filling.
    void SensorsAt(const Vec3d& point, std::vector<EntityId>& out) const;

    // As SensorsAt, for the sensors the line from `from` to `to` meets.
    void SensorsAlong(const Vec3d& from, const Vec3d& to, std::vector<EntityId>& out) const;

private:
    const PhysicsWorld* Simulation;
};
