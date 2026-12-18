#pragma once

// Internal Jolt-side header. Which static geometry a body, a character's sweep or
// a query meets: the level's static bodies, or one local collision set in their
// place (docs/physics/local-collision.md, "Who meets a set").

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

class StaticCollisionBodyFilter final : public JPH::BodyFilter
{
public:
    explicit StaticCollisionBodyFilter(StaticCollisionSource source)
        : Source(source)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override { return MeetsStaticCollision(body, Source); }

private:
    StaticCollisionSource Source;
};
