#pragma once

// Internal Jolt-side header. Which bodies a character's sweep or a query meets: by static
// geometry, the level's or one local collision set in its place
// (docs/physics/local-collision.md, "Who meets a set"), and by channel.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <physics/PhysicsTypes.h>

#include "PhysicsLayers.h"
#include "PhysicsWorldImpl.h"

class StaticCollisionLayerFilter final : public JPH::ObjectLayerFilter
{
public:
    StaticCollisionLayerFilter(const JPH::ObjectLayerFilter& base, StaticCollisionSource source)
        : Base(base)
        , Source(source)
    {
    }

    bool ShouldCollide(JPH::ObjectLayer layer) const override
    {
        if (layer == PhysicsObjectLayers::LocalCollision)
            return Source.UsesLocalSet && Source.LocalSet.IsValid();
        if (layer == PhysicsObjectLayers::Static && Source.UsesLocalSet)
            return false;
        return Base.ShouldCollide(layer);
    }

private:
    const JPH::ObjectLayerFilter& Base;
    StaticCollisionSource Source;
};

[[nodiscard]] inline bool MeetsLocalSet(PhysicsBodyId localSet, StaticCollisionSource source)
{
    return source.UsesLocalSet && localSet == source.LocalSet;
}

// Every local collision set but the source's is passed through.
[[nodiscard]] inline bool MeetsStaticCollision(const JPH::Body& body, StaticCollisionSource source)
{
    return body.GetObjectLayer() != PhysicsObjectLayers::LocalCollision || MeetsLocalSet(FromJph(body.GetID()), source);
}

[[nodiscard]] inline bool MeetsBody(const JPH::Body& body, StaticCollisionSource source, CollisionFilter collision)
{
    return MeetsStaticCollision(body, source) && FiltersMeet(CollisionOf(body.GetCollisionGroup()), collision);
}

class MetBodyFilter : public JPH::BodyFilter
{
public:
    MetBodyFilter(StaticCollisionSource source, CollisionFilter collision)
        : Source(source)
        , Collision(collision)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override { return MeetsBody(body, Source, Collision); }

private:
    StaticCollisionSource Source;
    CollisionFilter Collision;
};

// And passes through what `self` is excluded from, and through what reaches to where it stands
// through an opening it is not at.
class MetByBodyFilter final : public MetBodyFilter
{
public:
    MetByBodyFilter(StaticCollisionSource source, CollisionFilter collision, const BodyPairFilters& pairs,
                    PhysicsBodyId self, const Vec3d& centre)
        : MetBodyFilter(source, collision)
        , Pairs(pairs)
        , Self(self)
        , Source(source)
        , Centre(centre)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        const PhysicsBodyId met = FromJph(body.GetID());
        return MetBodyFilter::ShouldCollideLocked(body) && !Pairs.Excludes(Self, met)
            && !Pairs.ReachesThroughItsOpening(met, Source, Centre);
    }

private:
    const BodyPairFilters& Pairs;
    PhysicsBodyId Self;
    StaticCollisionSource Source;
    Vec3d Centre;
};
