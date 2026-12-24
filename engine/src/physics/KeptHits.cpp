#include "KeptHits.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>

#include <algorithm>

namespace
{
// A box square to the opening. None for a shape that is all behind it.
std::optional<JPH::TransformedShape> BoxAroundPartInFront(const Plane& opening, const JPH::TransformedShape& shape)
{
    const JPH::Quat rotation = JPH::Quat::sFromTo(JPH::Vec3::sAxisZ(), ToJph(opening.Normal));
    const JPH::RMat44 openingToWorld =
        JPH::RMat44::sRotationTranslation(rotation, ToJphR(opening.Normal * -opening.D));
    const JPH::RMat44 shapeToOpening =
        openingToWorld.InversedRotationTranslation() * shape.GetCenterOfMassTransform();

    JPH::AABox bounds = shape.mShape->GetWorldSpaceBounds(shapeToOpening.ToMat44(), shape.GetShapeScale());
    bounds.mMin.SetZ(std::max(bounds.mMin.GetZ(), 0.0f));
    if (bounds.mMin.GetZ() >= bounds.mMax.GetZ())
        return std::nullopt;

    return JPH::TransformedShape(openingToWorld * bounds.GetCenter(), rotation,
                                 new JPH::BoxShape(bounds.GetExtent(), 0.0f), shape.mBodyID);
}

bool MeetsPartInFront(const Plane& opening, const JPH::TransformedShape& cut, const JPH::TransformedShape& whole)
{
    const std::optional<JPH::TransformedShape> box = BoxAroundPartInFront(opening, cut);
    if (!box)
        return false;
    JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
    whole.CollideShape(box->mShape, box->GetShapeScale(), box->GetCenterOfMassTransform(), {}, box->mShapePositionCOM,
                       hit);
    return hit.HadHit();
}
} // namespace

std::optional<JPH::RayCastResult> HitInFront(const Plane& opening, const JPH::RRayCast& cast,
                                             const JPH::RayCastResult& hit, const JPH::TransformedShape& body)
{
    if (!IsBehindOpening(opening, FromJphR(cast.GetPointOnRay(hit.mFraction))))
        return hit;

    // One that comes from behind may be inside the body where it passes the plane.
    const float distanceBehind = -opening.SignedDistanceTo(FromJphR(cast.mOrigin));
    const float travelForward = opening.Normal.Dot(FromJph(cast.mDirection));
    if (distanceBehind <= 0.0f || travelForward <= distanceBehind)
        return std::nullopt;
    const float atPlane = distanceBehind / travelForward;
    const float left = 1.0f - atPlane;
    JPH::RayCastResult later;
    if (!body.CastRay(JPH::RRayCast{ cast.GetPointOnRay(atPlane), left * cast.mDirection }, later))
        return std::nullopt;
    later.mFraction = atPlane + left * later.mFraction;
    return later;
}

std::optional<JPH::ShapeCastResult> HitInFront(const Plane& opening, const JPH::RShapeCast& cast,
                                               const JPH::ShapeCastResult& hit, const JPH::TransformedShape& body)
{
    if (!IsBehindOpening(opening, FromJph(hit.mContactPointOn2)))
        return hit;

    const std::optional<JPH::TransformedShape> box = BoxAroundPartInFront(opening, body);
    if (!box)
        return std::nullopt;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> later;
    box->CastShape(cast, {}, JPH::RVec3::sZero(), later);
    if (!later.HadHit())
        return std::nullopt;
    // The box is wider than what it is around, so the cast may meet it before it meets the body.
    later.mHit.mFraction = std::max(later.mHit.mFraction, hit.mFraction);
    later.mHit.mSubShapeID2 = hit.mSubShapeID2;
    return later.mHit;
}

// Each is asked with the box around the other's part, which is nearer the truth than either box alone.
bool OverlapInFront(const Plane& opening, const JPH::TransformedShape& a, const JPH::TransformedShape& b)
{
    return MeetsPartInFront(opening, a, b) && MeetsPartInFront(opening, b, a);
}
