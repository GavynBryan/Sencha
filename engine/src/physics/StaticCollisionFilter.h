#pragma once

// Internal Jolt-side header. Which bodies a character's sweep or a query meets: by static
// geometry, the level's or one local collision set in its place
// (docs/physics/local-collision.md, "Who meets a set"), by channel, and by which side of a link a body is on.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <physics/PhysicsTypes.h>

#include <optional>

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

protected:
    StaticCollisionSource Source;

private:
    CollisionFilter Collision;
};

// The opening behind which `body`, or an image of one, is not there for what meets `source`: that part of it is on
// the other side of a link.
[[nodiscard]] inline std::optional<Plane> OpeningThatCuts(const PhysicsWorldImpl& world, const JPH::Body& body,
                                                          StaticCollisionSource source)
{
    const PhysicsBodyId id = FromJph(body.GetID());
    if (const BodyInOpening* const through = world.Images.SourceOf(id))
        return Plane::FromNormalAndPoint(through->Exit.Frame.Normal, through->Exit.Frame.Origin);
    const Plane* const opening = world.PairFilters.OpeningReachedThrough(id, source);
    return opening != nullptr ? std::optional(*opening) : std::nullopt;
}

// And passes through what `self` is excluded from, through a body or an image from behind its opening, through a
// character that is not in its way, and through its own image.
class MetByBodyFilter final : public MetBodyFilter
{
public:
    MetByBodyFilter(StaticCollisionSource source, CollisionFilter collision, const PhysicsWorldImpl& world,
                    PhysicsBodyId self, const Vec3d& centre)
        : MetBodyFilter(source, collision)
        , World(world)
        , Self(self)
        , Centre(centre)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        const PhysicsBodyId real = World.Images.RealBody(FromJph(body.GetID()));
        if (!MetBodyFilter::ShouldCollideLocked(body) || real == Self || World.PairFilters.Excludes(Self, real))
            return false;
        if (IsOfCharacter(body.GetObjectLayer()) && World.Characters.GoesThrough(Self, real))
            return false;
        const std::optional<Plane> opening = OpeningThatCuts(World, body, Source);
        return !opening || !IsBehindOpening(*opening, Centre);
    }

private:
    const PhysicsWorldImpl& World;
    PhysicsBodyId Self;
    Vec3d Centre;
};
