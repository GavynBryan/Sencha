#pragma once

// Internal Jolt-side header. The closest hit of a cast on what is there for it: past each triangle whose source it
// ignores, and past the part of a body behind the opening it goes through (docs/physics/rigid-bodies.md, "Images
// through a link").

#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <optional>
#include <span>
#include <utility>

inline Vec3d PlaceOfHit(const JPH::RRayCast& cast, const JPH::RayCastResult& hit)
{
    return FromJphR(cast.GetPointOnRay(hit.mFraction));
}

inline Vec3d PlaceOfHit(const JPH::RShapeCast&, const JPH::ShapeCastResult& hit)
{
    return FromJph(hit.mContactPointOn2);
}

// The first hit of what is left of the cast from `start`, a fraction of it, on.
inline std::optional<JPH::RayCastResult> FirstHitFrom(float start, const JPH::RRayCast& cast,
                                                      const JPH::TransformedShape& body)
{
    const float left = 1.0f - start;
    JPH::RayCastResult hit;
    if (!body.CastRay(JPH::RRayCast{ cast.GetPointOnRay(start), left * cast.mDirection }, hit))
        return std::nullopt;
    hit.mFraction = start + left * hit.mFraction;
    return hit;
}

inline std::optional<JPH::ShapeCastResult> FirstHitFrom(float start, const JPH::RShapeCast& cast,
                                                        const JPH::TransformedShape& body)
{
    const float left = 1.0f - start;
    const JPH::RMat44 from = cast.mCenterOfMassStart.PostTranslated(start * cast.mDirection);
    const JPH::RShapeCast rest(cast.mShape, cast.mScale, from, left * cast.mDirection);
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> closest;
    body.CastShape(rest, JPH::ShapeCastSettings{}, JPH::RVec3::sZero(), closest);
    if (!closest.HadHit())
        return std::nullopt;
    closest.mHit.mFraction = start + left * closest.mHit.mFraction;
    return closest.mHit;
}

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

    void OnBody(const JPH::Body& body) override
    {
        Opening = OpeningThatCuts(World, body, Source);
        LookedInFront = false;
    }

    void AddHit(const Result& hit) override
    {
        const JPH::TransformedShape* const body = this->GetContext();
        if (body != nullptr && IgnoresTriangle(World, Ignored, body->mBodyID, *body->mShape, hit.mSubShapeID2))
            return;
        if (!Opening || !IsBehindOpening(*Opening, PlaceOfHit(Path, hit)))
            KeepIfCloser(hit);
        else if (body != nullptr && !std::exchange(LookedInFront, true))
            LookInFront(*body);
    }

    std::optional<Result> Best;

private:
    // A cast that comes from behind the opening may come out of it inside the body.
    void LookInFront(const JPH::TransformedShape& body)
    {
        const float rise = Opening->Normal.Dot(FromJph(Path.mDirection));
        const float behind = -Opening->SignedDistanceTo(FromJphR(Path.GetPointOnRay(0.0f)));
        if (behind <= 0.0f || rise <= behind)
            return;
        if (const std::optional<Result> hit = FirstHitFrom(behind / rise, Path, body))
            KeepIfCloser(*hit);
    }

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
    bool LookedInFront = false;
};
