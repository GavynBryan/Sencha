#include <physics/PhysicsQueries.h>

#include "JoltStartup.h"
#include "PhysicsLayers.h"

#include "HitSource.h"
#include "KeptHits.h"
#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <optional>
#include <span>

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <physics/LinkPath.h>
#include <physics/RigidBodyBinding.h> // UnpackEntity
#include <physics/PhysicsWorld.h>

namespace
{
class QueryBodyFilter final : public JPH::BodyFilter
{
public:
    explicit QueryBodyFilter(const PhysicsQueryFilter& filter)
        : Filter(filter)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        if (!MeetsBody(body, Filter.StaticCollision, Filter.Collision))
            return false;
        if (body.IsSensor() && !Filter.IncludeTriggers)
            return false;
        if (!Filter.IncludeCharacters && body.GetObjectLayer() == PhysicsObjectLayers::CharacterBody)
            return false;
        if (!Filter.IncludeStatic && body.IsStatic())
            return false;
        return !IsIgnored(Filter.IgnoreEntities, UnpackEntity(body.GetUserData()));
    }

private:
    const PhysicsQueryFilter& Filter;
};

class QueriedLayers final : public JPH::ObjectLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer != PhysicsObjectLayers::CharacterImage; }
};

// Every layer a query looks in, with the level's static geometry or a set in its place.
StaticCollisionLayerFilter LayersFor(StaticCollisionSource source)
{
    static const QueriedLayers queried;
    return StaticCollisionLayerFilter(queried, source);
}

// Whether a hit on a body that the body filter lets through may still be on nothing for the query: `ignored` can name
// triangles of a body given triangle sources, and one in an opening is partly on the other side of its link.
bool MustCheckEachHit(const PhysicsWorldImpl& world, std::span<const EntityId> ignored)
{
    return (!ignored.empty() && !world.TriangleSources.empty()) || !world.InOpenings.empty();
}

// The closest hit by the backend's single-hit cast.
std::optional<JPH::RayCastResult> ClosestRayHit(const PhysicsWorldImpl& impl, const JPH::RRayCast& ray,
                                                const JPH::BodyFilter& bodyFilter, StaticCollisionSource source)
{
    JPH::RayCastResult result;
    if (!impl.System.GetNarrowPhaseQuery().CastRay(ray, result, {}, LayersFor(source), bodyFilter))
        return std::nullopt;
    return result;
}

// The closest hit on what is there for the query. Settings as the single-hit cast has
// them: convex shapes solid, the backs of triangles struck.
std::optional<JPH::RayCastResult> ClosestKeptRayHit(const PhysicsWorldImpl& impl, const JPH::RRayCast& ray,
                                                    const JPH::BodyFilter& bodyFilter, StaticCollisionSource source,
                                                    std::span<const EntityId> ignored)
{
    JPH::RayCastSettings settings;
    settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    ClosestKeptHit<JPH::CastRayCollector, JPH::RRayCast> collector(impl, ray, source, ignored);
    impl.System.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, LayersFor(source), bodyFilter);
    return collector.Best;
}

// What a ray's hit and a sweep's both say of the body they struck.
template <typename Hit>
void NameStruck(const PhysicsWorldImpl& world, const JPH::Body& body, const JPH::SubShapeID& part, Hit& hit)
{
    const TriangleSource struck = SourceOfHit(world, body, part);
    hit.Entity = struck.Entity;
    hit.Carried = struck.Carried;
    hit.SurfaceKind = struck.Surface.Kind;
    hit.Region = RegionOf(*body.GetShape(), part);
    hit.OnStaticBody = body.IsStatic();
}

RaycastHit CastRay(const PhysicsWorld& world,
                   const Vec3d& origin,
                   const Vec3d& direction,
                   float maxDistance,
                   const JPH::BodyFilter& bodyFilter,
                   StaticCollisionSource source,
                   std::span<const EntityId> ignored)
{
    const PhysicsWorldImpl& impl = world.Internal();

    const JPH::RRayCast ray{ ToJphR(origin), ToJph(direction) * maxDistance };
    const std::optional<JPH::RayCastResult> closest = MustCheckEachHit(impl, ignored)
        ? ClosestKeptRayHit(impl, ray, bodyFilter, source, ignored)
        : ClosestRayHit(impl, ray, bodyFilter, source);
    if (!closest)
        return RaycastHit{};
    const JPH::RayCastResult& result = *closest;

    RaycastHit hit;
    hit.Hit = true;
    hit.Distance = result.mFraction * maxDistance;
    const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    hit.Point = FromJphR(point);
    if (const BodyInOpening* const through = impl.Images.SourceOf(FromJph(result.mBodyID)))
        hit.SticksOutOf = OtherEnd(through->At);

    JPH::BodyLockRead lock(impl.System.GetBodyLockInterface(), result.mBodyID);
    if (lock.Succeeded())
    {
        const JPH::Body& body = lock.GetBody();
        hit.Normal = FromJph(body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
        NameStruck(impl, body, result.mSubShapeID2, hit);
    }
    return hit;
}
} // namespace

RaycastHit PhysicsQueries::Raycast(const Vec3d& origin, const Vec3d& direction, float maxDistance) const
{
    return CastRay(*Simulation, origin, direction, maxDistance, JPH::BodyFilter{}, {}, {});
}

RaycastHit PhysicsQueries::Raycast(const Vec3d& origin,
                                   const Vec3d& unitDirection,
                                   float maxDistance,
                                   const PhysicsQueryFilter& filter) const
{
    assert(std::abs(unitDirection.SqrMagnitude() - 1.0) < 1e-3 && "Raycast direction must be normalized");
    return CastRay(*Simulation, origin, unitDirection, maxDistance, QueryBodyFilter{ filter },
                   filter.StaticCollision, filter.IgnoreEntities);
}

std::optional<float> PhysicsQueries::RaycastBody(PhysicsBodyId body, const Vec3d& origin, const Vec3d& unitDirection,
                                                 float maxDistance) const
{
    const JPH::BodyLockRead lock(Simulation->Internal().System.GetBodyLockInterface(), ToJph(body));
    if (!lock.Succeeded())
        return std::nullopt;
    JPH::RayCastResult result;
    const JPH::RRayCast ray{ ToJphR(origin), ToJph(unitDirection) * maxDistance };
    if (!lock.GetBody().GetTransformedShape().CastRay(ray, result))
        return std::nullopt;
    return result.mFraction * maxDistance;
}

namespace
{
// The surface is only found when asked for: shots at hit regions have no use for it.
std::optional<ShapeRayHit> CastRayAtShape(const CollisionShape& shape, const Transform3f& pose, const Vec3d& origin,
                                          const Vec3d& unitDirection, float maxDistance, bool wantsSurface)
{
    // No world need exist yet to build the shape.
    EnsureJoltRegistered();
    const JPH::ShapeRefC jShape = BuildShape(ScaledCollisionShape(shape, pose.Scale));
    if (jShape == nullptr || !(maxDistance > 0.0f))
        return std::nullopt;
    const Quatf turn = pose.Rotation.Normalized();
    const Quatf inverse = turn.Inverse();
    const Vec3d localOrigin = inverse.RotateVector(origin - pose.Position);
    const Vec3d localReach = inverse.RotateVector(unitDirection * maxDistance);
    const JPH::RayCast ray(ToJph(localOrigin), ToJph(localReach));
    JPH::RayCastResult hit;
    if (!jShape->CastRay(ray, JPH::SubShapeIDCreator(), hit))
        return std::nullopt;
    ShapeRayHit found{ .Distance = hit.mFraction * maxDistance };
    if (wantsSurface)
        found.Normal =
            turn.RotateVector(FromJph(jShape->GetSurfaceNormal(hit.mSubShapeID2, ray.GetPointOnRay(hit.mFraction))));
    return found;
}
} // namespace

std::optional<float> RaycastShape(const CollisionShape& shape, const Transform3f& pose, const Vec3d& origin,
                                  const Vec3d& unitDirection, float maxDistance)
{
    const std::optional<ShapeRayHit> hit = CastRayAtShape(shape, pose, origin, unitDirection, maxDistance, false);
    return hit ? std::optional(hit->Distance) : std::nullopt;
}

std::optional<ShapeRayHit> RaycastShapeSurface(const CollisionShape& shape, const Transform3f& pose,
                                               const Vec3d& origin, const Vec3d& unitDirection, float maxDistance)
{
    return CastRayAtShape(shape, pose, origin, unitDirection, maxDistance, true);
}

namespace
{
ShapeSweepHit CastShape(const PhysicsWorld& world,
                        const CollisionShape& shape,
                        const Vec3d& origin,
                        const Quatf& rotation,
                        const Vec3d& direction,
                        float maxDistance,
                        const JPH::BodyFilter& bodyFilter,
                        StaticCollisionSource source,
                        std::span<const EntityId> ignored)
{
    const JPH::ShapeRefC jShape = BuildShape(shape);
    if (jShape == nullptr)
        return ShapeSweepHit{};

    const PhysicsWorldImpl& impl = world.Internal();
    const JPH::NarrowPhaseQuery& query = impl.System.GetNarrowPhaseQuery();

    const JPH::RMat44 start = JPH::RMat44::sRotationTranslation(ToJph(rotation), ToJphR(origin));
    const JPH::RShapeCast cast(jShape, JPH::Vec3::sReplicate(1.0f), start, ToJph(direction) * maxDistance);

    JPH::ShapeCastSettings settings;
    ClosestKeptHit<JPH::CastShapeCollector, JPH::RShapeCast> collector(impl, cast, source, ignored);
    query.CastShape(cast, settings, JPH::RVec3::sZero(), collector, {}, LayersFor(source), bodyFilter);
    if (!collector.Best)
        return ShapeSweepHit{};
    const JPH::ShapeCastResult& result = *collector.Best;

    ShapeSweepHit hit;
    hit.Hit = true;
    hit.Fraction = result.mFraction;
    hit.Point = FromJph(result.mContactPointOn2);
    // mPenetrationAxis points from the sweeping shape into the hit body; the
    // surface normal facing the sweeper is its negation.
    hit.Normal = FromJph(-result.mPenetrationAxis.Normalized());
    const JPH::BodyLockRead lock(impl.System.GetBodyLockInterface(), result.mBodyID2);
    if (lock.Succeeded())
        NameStruck(impl, lock.GetBody(), result.mSubShapeID2, hit);
    return hit;
}

void SortUnique(std::vector<EntityId>& entities)
{
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
}

void CollideShape(const PhysicsWorld& world,
                  const CollisionShape& shape,
                  const Vec3d& position,
                  const Quatf& rotation,
                  std::vector<EntityId>& out,
                  const JPH::BodyFilter& bodyFilter,
                  StaticCollisionSource source,
                  std::span<const EntityId> ignored)
{
    out.clear();

    const JPH::ShapeRefC jShape = BuildShape(shape);
    if (jShape == nullptr)
        return;

    const PhysicsWorldImpl& impl = world.Internal();
    const JPH::NarrowPhaseQuery& query = impl.System.GetNarrowPhaseQuery();

    const JPH::RMat44 transform = JPH::RMat44::sRotationTranslation(ToJph(rotation), ToJphR(position));
    JPH::CollideShapeSettings settings;
    const JPH::TransformedShape placed(transform.GetTranslation(), transform.GetQuaternion(), jShape, JPH::BodyID());
    AllKeptHits collector(impl, source, placed);
    query.CollideShape(jShape, JPH::Vec3::sReplicate(1.0f), transform, settings, JPH::RVec3::sZero(), collector, {},
                       LayersFor(source), bodyFilter);

    for (const JPH::CollideShapeResult& result : collector.mHits)
    {
        const EntityId entity = SourceOfHit(impl, result.mBodyID2, result.mSubShapeID2).Entity;
        if (!IsIgnored(ignored, entity))
            out.push_back(entity);
    }

    SortUnique(out);
}
} // namespace

ShapeSweepHit PhysicsQueries::SweepShape(
    const CollisionShape& shape,
    const Vec3d& origin,
    const Quatf& rotation,
    const Vec3d& direction,
    float maxDistance) const
{
    return CastShape(*Simulation, shape, origin, rotation, direction, maxDistance, JPH::BodyFilter{}, {}, {});
}

ShapeSweepHit PhysicsQueries::SweepShape(
    const CollisionShape& shape,
    const Vec3d& origin,
    const Quatf& rotation,
    const Vec3d& direction,
    float maxDistance,
    const PhysicsQueryFilter& filter) const
{
    return CastShape(*Simulation, shape, origin, rotation, direction, maxDistance, QueryBodyFilter{ filter },
                     filter.StaticCollision, filter.IgnoreEntities);
}

void PhysicsQueries::OverlapShape(
    const CollisionShape& shape,
    const Vec3d& position,
    const Quatf& rotation,
    std::vector<EntityId>& out) const
{
    CollideShape(*Simulation, shape, position, rotation, out, JPH::BodyFilter{}, {}, {});
}

void PhysicsQueries::OverlapShape(
    const CollisionShape& shape,
    const Vec3d& position,
    const Quatf& rotation,
    std::vector<EntityId>& out,
    const PhysicsQueryFilter& filter) const
{
    CollideShape(*Simulation, shape, position, rotation, out, QueryBodyFilter{ filter }, filter.StaticCollision,
                 filter.IgnoreEntities);
}

namespace
{
// What a query for sensors alone meets.
struct OnlySensors
{
    JPH::SpecifiedBroadPhaseLayerFilter BroadPhase{ PhysicsBroadPhaseLayers::NonMoving };
    JPH::SpecifiedObjectLayerFilter Objects{ PhysicsObjectLayers::Trigger };
};

// The entity of each hit, once and in identity order.
template <typename Hits>
void EntitiesOf(const PhysicsWorldImpl& impl, const Hits& hits, std::vector<EntityId>& out)
{
    out.clear();
    for (const auto& hit : hits)
        out.push_back(SourceOfHit(impl, hit.mBodyID, hit.mSubShapeID2).Entity);
    SortUnique(out);
}
} // namespace

void PhysicsQueries::SensorsAt(const Vec3d& point, std::vector<EntityId>& out) const
{
    const PhysicsWorldImpl& impl = Simulation->Internal();
    const OnlySensors sensors;
    JPH::AllHitCollisionCollector<JPH::CollidePointCollector> collector;
    impl.System.GetNarrowPhaseQuery().CollidePoint(ToJphR(point), collector, sensors.BroadPhase, sensors.Objects);
    EntitiesOf(impl, collector.mHits, out);
}

void PhysicsQueries::SensorsAlong(const Vec3d& from, const Vec3d& to, std::vector<EntityId>& out) const
{
    const PhysicsWorldImpl& impl = Simulation->Internal();
    const OnlySensors sensors;
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> collector;
    impl.System.GetNarrowPhaseQuery().CastRay(JPH::RRayCast(ToJphR(from), ToJph(to - from)), JPH::RayCastSettings(),
                                              collector, sensors.BroadPhase, sensors.Objects);
    EntitiesOf(impl, collector.mHits, out);
}
