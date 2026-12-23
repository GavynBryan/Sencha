#include <physics/PhysicsQueries.h>

#include "JoltStartup.h"
#include "PhysicsLayers.h"

#include "ClosestKeptHit.h"
#include "HitSource.h"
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
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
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
        return !IsIgnored(Filter.IgnoreEntities, UnpackEntity(body.GetUserData()));
    }

private:
    const PhysicsQueryFilter& Filter;
};

// Every layer, with the level's static geometry or a set in its place.
StaticCollisionLayerFilter LayersFor(StaticCollisionSource source)
{
    static const JPH::ObjectLayerFilter every;
    return StaticCollisionLayerFilter(every, source);
}

// Whether only part of a body that the body filter lets through may be there for the query: `ignored` can name
// triangles of a body given triangle sources, and one that goes through an opening has an image.
bool MeetsPartsOfBodies(const PhysicsWorldImpl& world, std::span<const EntityId> ignored)
{
    return (!ignored.empty() && !world.TriangleSources.empty()) || world.Images.Count() > 0;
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
    const std::optional<JPH::RayCastResult> closest = MeetsPartsOfBodies(impl, ignored)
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
        const TriangleSource struck = SourceOfHit(impl, body, result.mSubShapeID2);
        hit.Entity = struck.Entity;
        hit.Carried = struck.Carried;
        hit.SurfaceKind = struck.Surface.Kind;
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
    const TriangleSource struck = SourceOfHit(impl, result.mBodyID2, result.mSubShapeID2);
    hit.Entity = struck.Entity;
    hit.Carried = struck.Carried;
    hit.SurfaceKind = struck.Surface.Kind;
    return hit;
}

void SortUnique(std::vector<EntityId>& entities)
{
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
}

struct PlacedShape
{
    const JPH::Shape& Shape;
    JPH::RMat44 CentreOfMass;
};

// Whether `whole` meets the box around what of `cut` is in front of `opening`.
bool MeetsBoxAroundFront(const Plane& opening, const PlacedShape& cut, const PlacedShape& whole)
{
    const JPH::Quat turn = JPH::Quat::sFromTo(JPH::Vec3::sAxisZ(), ToJph(opening.Normal));
    const JPH::RMat44 onPlane = JPH::RMat44::sRotationTranslation(turn, ToJphR(opening.Normal * -opening.D));
    JPH::AABox front = cut.Shape.GetWorldSpaceBounds(
        (onPlane.InversedRotationTranslation() * cut.CentreOfMass).ToMat44(), JPH::Vec3::sOne());
    front.mMin.SetZ(std::max(front.mMin.GetZ(), 0.0f));
    if (front.mMin.GetZ() >= front.mMax.GetZ())
        return false;
    const JPH::RMat44 place = onPlane.PreTranslated(front.GetCenter());
    const JPH::RVec3 base = place.GetTranslation();
    JPH::BoxShape box(front.GetExtent(), 0.0f);
    box.SetEmbedded();
    JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> met;
    JPH::CollisionDispatch::sCollideShapeVsShape(&box, &whole.Shape, JPH::Vec3::sOne(), JPH::Vec3::sOne(),
                                                 place.PostTranslated(-base).ToMat44(),
                                                 whole.CentreOfMass.PostTranslated(-base).ToMat44(), {}, {},
                                                 JPH::CollideShapeSettings{}, met);
    return met.HadHit();
}

// Of two that overlap somewhere. Each is asked with the box around the other's part, which is nearer the truth than
// either box alone.
bool OverlapInFront(const Plane& opening, const PlacedShape& a, const PlacedShape& b)
{
    return MeetsBoxAroundFront(opening, a, b) && MeetsBoxAroundFront(opening, b, a);
}

// Keeps every hit on what is there for the query.
class AllKeptHits final : public JPH::AllHitCollisionCollector<JPH::CollideShapeCollector>
{
public:
    AllKeptHits(const PhysicsWorldImpl& world, StaticCollisionSource source, const PlacedShape& query)
        : World(world)
        , Source(source)
        , Query(query)
    {
    }

    void OnBody(const JPH::Body& body) override { Opening = OpeningThatCuts(World, body, Source); }

    void AddHit(const JPH::CollideShapeResult& hit) override
    {
        const JPH::TransformedShape& body = *GetContext();
        if (!Opening || !IsBehindOpening(*Opening, FromJph(hit.mContactPointOn2))
            || OverlapInFront(*Opening, Query, { *body.mShape, body.GetCenterOfMassTransform() }))
            AllHitCollisionCollector::AddHit(hit);
    }

private:
    const PhysicsWorldImpl& World;
    StaticCollisionSource Source;
    PlacedShape Query;
    std::optional<Plane> Opening; // of the body being looked at
};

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
    AllKeptHits collector(impl, source, { *jShape, transform });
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
