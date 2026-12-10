#include <physics/PhysicsQueries.h>

#include "JoltStartup.h"
#include "PhysicsLayers.h"

#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <algorithm>
#include <cassert>
#include <cmath>

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <physics/RigidBodyBinding.h> // UnpackEntity
#include <physics/PhysicsWorld.h>

namespace
{
EntityId EntityOf(const JPH::PhysicsSystem& system, JPH::BodyID body)
{
    JPH::BodyLockRead lock(system.GetBodyLockInterface(), body);
    if (lock.Succeeded())
        return UnpackEntity(lock.GetBody().GetUserData());
    return EntityId{};
}

class QueryBodyFilter final : public JPH::BodyFilter
{
public:
    explicit QueryBodyFilter(const PhysicsQueryFilter& filter)
        : Filter(filter)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        if (!MeetsStaticCollision(body, Filter.StaticCollision))
            return false;
        if (body.IsSensor() && !Filter.IncludeTriggers)
            return false;
        if (!Filter.IncludeCharacters && body.GetObjectLayer() == PhysicsObjectLayers::CharacterBody)
            return false;
        const EntityId entity = UnpackEntity(body.GetUserData());
        return std::find(Filter.IgnoreEntities.begin(), Filter.IgnoreEntities.end(), entity)
            == Filter.IgnoreEntities.end();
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

RaycastHit CastRay(const PhysicsWorld& world,
                   const Vec3d& origin,
                   const Vec3d& direction,
                   float maxDistance,
                   const JPH::BodyFilter& bodyFilter,
                   StaticCollisionSource source)
{
    const JPH::PhysicsSystem& system = world.Internal().System;
    const JPH::NarrowPhaseQuery& query = system.GetNarrowPhaseQuery();

    const JPH::RRayCast ray{ ToJphR(origin), ToJph(direction) * maxDistance };
    JPH::RayCastResult result;
    if (!query.CastRay(ray, result, {}, LayersFor(source), bodyFilter))
        return RaycastHit{};

    RaycastHit hit;
    hit.Hit = true;
    hit.Distance = result.mFraction * maxDistance;
    const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    hit.Point = FromJphR(point);

    JPH::BodyLockRead lock(system.GetBodyLockInterface(), result.mBodyID);
    if (lock.Succeeded())
    {
        const JPH::Body& body = lock.GetBody();
        hit.Normal = FromJph(body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
        hit.Entity = UnpackEntity(body.GetUserData());
    }
    return hit;
}
} // namespace

RaycastHit PhysicsQueries::Raycast(const Vec3d& origin, const Vec3d& direction, float maxDistance) const
{
    return CastRay(*Simulation, origin, direction, maxDistance, JPH::BodyFilter{}, {});
}

RaycastHit PhysicsQueries::Raycast(const Vec3d& origin,
                                   const Vec3d& unitDirection,
                                   float maxDistance,
                                   const PhysicsQueryFilter& filter) const
{
    assert(std::abs(unitDirection.SqrMagnitude() - 1.0) < 1e-3 && "Raycast direction must be normalized");
    return CastRay(*Simulation, origin, unitDirection, maxDistance, QueryBodyFilter{ filter },
                   filter.StaticCollision);
}

std::optional<float> RaycastShape(const CollisionShape& shape, const Transform3f& pose, const Vec3d& origin,
                                  const Vec3d& unitDirection, float maxDistance)
{
    // No world need exist yet to build the shape.
    EnsureJoltRegistered();
    const JPH::ShapeRefC jShape = BuildShape(ScaledCollisionShape(shape, pose.Scale));
    if (jShape == nullptr || !(maxDistance > 0.0f))
        return std::nullopt;
    const Quatf inverse = pose.Rotation.Normalized().Inverse();
    const Vec3d localOrigin = inverse.RotateVector(origin - pose.Position);
    const Vec3d localReach = inverse.RotateVector(unitDirection * maxDistance);
    const JPH::RayCast ray(ToJph(localOrigin), ToJph(localReach));
    JPH::RayCastResult hit;
    if (!jShape->CastRay(ray, JPH::SubShapeIDCreator(), hit))
        return std::nullopt;
    return hit.mFraction * maxDistance;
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
                        StaticCollisionSource source)
{
    const JPH::ShapeRefC jShape = BuildShape(shape);
    if (jShape == nullptr)
        return ShapeSweepHit{};

    const JPH::PhysicsSystem& system = world.Internal().System;
    const JPH::NarrowPhaseQuery& query = system.GetNarrowPhaseQuery();

    const JPH::RMat44 start = JPH::RMat44::sRotationTranslation(ToJph(rotation), ToJphR(origin));
    const JPH::RShapeCast cast(jShape, JPH::Vec3::sReplicate(1.0f), start, ToJph(direction) * maxDistance);

    JPH::ShapeCastSettings settings;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    query.CastShape(cast, settings, JPH::RVec3::sZero(), collector, {}, LayersFor(source), bodyFilter);
    if (!collector.HadHit())
        return ShapeSweepHit{};

    ShapeSweepHit hit;
    hit.Hit = true;
    hit.Fraction = collector.mHit.mFraction;
    hit.Point = FromJph(collector.mHit.mContactPointOn2);
    // mPenetrationAxis points from the sweeping shape into the hit body; the
    // surface normal facing the sweeper is its negation.
    hit.Normal = FromJph(-collector.mHit.mPenetrationAxis.Normalized());
    hit.Entity = EntityOf(system, collector.mHit.mBodyID2);
    return hit;
}

void CollideShape(const PhysicsWorld& world,
                  const CollisionShape& shape,
                  const Vec3d& position,
                  const Quatf& rotation,
                  std::vector<EntityId>& out,
                  const JPH::BodyFilter& bodyFilter,
                  StaticCollisionSource source)
{
    out.clear();

    const JPH::ShapeRefC jShape = BuildShape(shape);
    if (jShape == nullptr)
        return;

    const JPH::PhysicsSystem& system = world.Internal().System;
    const JPH::NarrowPhaseQuery& query = system.GetNarrowPhaseQuery();

    const JPH::RMat44 transform = JPH::RMat44::sRotationTranslation(ToJph(rotation), ToJphR(position));
    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    query.CollideShape(jShape, JPH::Vec3::sReplicate(1.0f), transform, settings, JPH::RVec3::sZero(), collector, {},
                       LayersFor(source), bodyFilter);

    for (const JPH::CollideShapeResult& result : collector.mHits)
        out.push_back(EntityOf(system, result.mBodyID2));

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}
} // namespace

ShapeSweepHit PhysicsQueries::SweepShape(
    const CollisionShape& shape,
    const Vec3d& origin,
    const Quatf& rotation,
    const Vec3d& direction,
    float maxDistance) const
{
    return CastShape(*Simulation, shape, origin, rotation, direction, maxDistance, JPH::BodyFilter{}, {});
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
                     filter.StaticCollision);
}

void PhysicsQueries::OverlapShape(
    const CollisionShape& shape,
    const Vec3d& position,
    const Quatf& rotation,
    std::vector<EntityId>& out) const
{
    CollideShape(*Simulation, shape, position, rotation, out, JPH::BodyFilter{}, {});
}

void PhysicsQueries::OverlapShape(
    const CollisionShape& shape,
    const Vec3d& position,
    const Quatf& rotation,
    std::vector<EntityId>& out,
    const PhysicsQueryFilter& filter) const
{
    CollideShape(*Simulation, shape, position, rotation, out, QueryBodyFilter{ filter }, filter.StaticCollision);
}
