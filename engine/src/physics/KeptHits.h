#pragma once

// Internal Jolt-side header. The hits of a query on what is there for it: past each triangle whose source it ignores,
// and past the part of a body behind the opening it goes through (docs/physics/rigid-bodies.md, "Images through a
// link").

#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <optional>
#include <span>

// Where the cast that hit `body` first meets the part of it in front of `opening`: the hit itself where that is in
// front, a later one where it is not, or none.
[[nodiscard]] std::optional<JPH::RayCastResult> HitInFront(const Plane& opening, const JPH::RRayCast& cast,
                                                           const JPH::RayCastResult& hit,
                                                           const JPH::TransformedShape& body);
// The same for a shape. One that first touches the part behind is cast again at a box around the part in front.
[[nodiscard]] std::optional<JPH::ShapeCastResult> HitInFront(const Plane& opening, const JPH::RShapeCast& cast,
                                                             const JPH::ShapeCastResult& hit,
                                                             const JPH::TransformedShape& body);

// Whether two that overlap somewhere do so in front of `opening`, going by a box around the part of each there.
[[nodiscard]] bool OverlapInFront(const Plane& opening, const JPH::TransformedShape& a,
                                  const JPH::TransformedShape& b);

// Points of the hits are in the world, so a shape's cast needs a base offset of zero.
template <typename Collector, typename Cast>
class ClosestKeptHit final : public Collector
{
public:
    using Result = typename Collector::ResultType;

    ClosestKeptHit(const PhysicsWorldImpl& world, const Cast& cast, StaticCollisionSource source,
                   std::span<const EntityId> ignored)
        : World(world)
        , Path(cast)
        , Source(source)
        , Ignored(ignored)
    {
    }

    void OnBody(const JPH::Body& body) override { Opening = OpeningThatCuts(World, body, Source); }

    void AddHit(const Result& hit) override
    {
        const JPH::TransformedShape& body = *this->GetContext();
        if (IgnoresTriangle(World, Ignored, body.mBodyID, *body.mShape, hit.mSubShapeID2))
            return;
        if (const std::optional<Result> kept = Opening ? HitInFront(*Opening, Path, hit, body) : hit)
            KeepIfCloser(*kept);
    }

    std::optional<Result> Best;

private:
    void KeepIfCloser(const Result& hit)
    {
        const float fraction = hit.GetEarlyOutFraction();
        if (Best && fraction >= Best->GetEarlyOutFraction())
            return;
        Best = hit;
        this->UpdateEarlyOutFraction(fraction);
    }

    const PhysicsWorldImpl& World;
    const Cast& Path;
    StaticCollisionSource Source;
    std::span<const EntityId> Ignored;
    std::optional<Plane> Opening; // of the body being looked at
};

// Every hit of an overlap by `query`, of points in the world.
class AllKeptHits final : public JPH::AllHitCollisionCollector<JPH::CollideShapeCollector>
{
public:
    AllKeptHits(const PhysicsWorldImpl& world, StaticCollisionSource source, const JPH::TransformedShape& query)
        : World(world)
        , Source(source)
        , Query(query)
    {
    }

    void OnBody(const JPH::Body& body) override { Opening = OpeningThatCuts(World, body, Source); }

    void AddHit(const JPH::CollideShapeResult& hit) override
    {
        if (!Opening || !IsBehindOpening(*Opening, FromJph(hit.mContactPointOn2))
            || OverlapInFront(*Opening, Query, *GetContext()))
            AllHitCollisionCollector::AddHit(hit);
    }

private:
    const PhysicsWorldImpl& World;
    StaticCollisionSource Source;
    const JPH::TransformedShape& Query;
    std::optional<Plane> Opening; // of the body being looked at
};
