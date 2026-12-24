#include "LinkContactDetection.h"

#include "PhysicsWorldImpl.h"

#include <math/geometry/3d/RigidMapping.h>
#include <physics/LinkPath.h>

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/ManifoldBetweenTwoFaces.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr std::size_t kPointsOfAPatch = 4;

// A resting body may sink this far into what it rests on.
float SlopOf(const PhysicsWorldImpl& world)
{
    return world.System.GetPhysicsSettings().mPenetrationSlop;
}

// Whether what touches at these two points does so through the opening, and not through the wall beside it. Two bodies
// that rest against that wall, one at each end, may each sink `slop` into it, so near to the plane counts as at it.
bool PassesOpening(const ApertureFrame& frame, const Vec3d& onFirst, const Vec3d& onSecond, float slop)
{
    const float first = ApertureSignedDistance(frame, onFirst);
    const float second = ApertureSignedDistance(frame, onSecond);
    if (first * second < 0.0f)
        return CrossAperture(frame, onFirst, onSecond, slop).has_value();
    const bool isAtThePlane = std::min(std::abs(first), std::abs(second)) < slop;
    const Vec3d& nearer = std::abs(first) < std::abs(second) ? onFirst : onSecond;
    return !isAtThePlane || InsideApertureRectangle(frame, ApertureCoordinates(frame, nearer), slop);
}

bool IsInFrontOf(const ApertureFrame& frame, const Vec3d& point)
{
    return ApertureSignedDistance(frame, point) >= -ApertureTolerance::CollisionCut;
}

// Whether the opening lets them touch where the first has `onFirst` and the second `onSecond`.
bool MayTouchAt(const LinkedPair& pair, float slop, JPH::Vec3Arg onFirst, JPH::Vec3Arg onSecond)
{
    const ApertureFrame& exit = pair.Opening.Exit.Frame;
    const Vec3d second = FromJphR(pair.Base + onSecond);
    if (!PassesOpening(exit, FromJphR(pair.Base + onFirst), second, slop))
        return false;
    const bool standInBothEnds = pair.SecondOpening != nullptr && pair.SecondOpening->At == OtherEnd(pair.Opening.At);
    if (standInBothEnds)
        return true;
    return IsInFrontOf(exit, second)
        && (pair.SecondOpening == nullptr || IsInFrontOf(pair.SecondOpening->Entry, second));
}

LinkContactPatch::Point PointAt(const LinkedPair& pair, JPH::Vec3Arg onFirst, JPH::Vec3Arg onSecond)
{
    return { .OnFirst = pair.FirstPose.InversedRotationTranslation() * onFirst,
             .OnSecond = pair.SecondPose.InversedRotationTranslation() * onSecond };
}

void ThinOut(JPH::Vec3Arg normal, JPH::ContactPoints& onFirst, JPH::ContactPoints& onSecond,
             [[maybe_unused]] JPH::RVec3Arg base)
{
    JPH::PruneContactPoints(normal, onFirst, onSecond JPH_IF_DEBUG_RENDERER(, base));
}

// The cast's own point may be a corner of two faces that meet flat, and one push there would spin both.
JPH::Vec3 MiddleOf(const JPH::ShapeCastResult& hit, float tolerance, [[maybe_unused]] JPH::RVec3Arg base)
{
    JPH::ContactPoints onFirst;
    JPH::ContactPoints onSecond;
    JPH::ManifoldBetweenTwoFaces(hit.mContactPointOn1, hit.mContactPointOn2, hit.mPenetrationAxis, tolerance,
                                 hit.mShape1Face, hit.mShape2Face, onFirst, onSecond JPH_IF_DEBUG_RENDERER(, base));
    JPH::Vec3 sum = JPH::Vec3::sZero();
    for (JPH::uint i = 0; i < onFirst.size(); ++i)
        sum += 0.5f * (onFirst[i] + onSecond[i]);
    return sum / static_cast<float>(onFirst.size());
}

// Gathers what touches or is about to into flat patches, as the backend does between two bodies in one space.
class PatchCollector final : public JPH::CollideShapeCollector
{
public:
    PatchCollector(const PhysicsWorldImpl& world, const LinkedPair& pair)
        : World(world)
        , Bodies(pair)
    {
    }

    void AddHit(const JPH::CollideShapeResult& hit) override
    {
        JPH::ContactPoints onFirst;
        JPH::ContactPoints onSecond;
        const JPH::PhysicsSettings& settings = World.System.GetPhysicsSettings();
        JPH::ManifoldBetweenTwoFaces(hit.mContactPointOn1, hit.mContactPointOn2, hit.mPenetrationAxis,
                                     settings.mSpeculativeContactDistance + settings.mManifoldTolerance,
                                     hit.mShape1Face, hit.mShape2Face, onFirst,
                                     onSecond JPH_IF_DEBUG_RENDERER(, Bodies.Base));
        const JPH::Vec3 normal = hit.mPenetrationAxis.Normalized();
        Gathered* patch = nullptr;
        for (JPH::uint i = 0; i < onFirst.size(); ++i)
        {
            if (!MayTouchAt(Bodies, SlopOf(World), onFirst[i], onSecond[i]))
                continue;
            if (patch == nullptr && (patch = FindOrAddPatch(hit, normal)) == nullptr)
                return;
            if (patch->OnFirst.size() == patch->OnFirst.capacity())
                ThinOut(patch->FirstNormal, patch->OnFirst, patch->OnSecond, Bodies.Base);
            patch->OnFirst.push_back(onFirst[i]);
            patch->OnSecond.push_back(onSecond[i]);
        }
    }

    void AddPatchesTo(std::vector<FoundLinkContact>& found) const
    {
        for (Gathered patch : Patches)
        {
            const JPH::Vec3 normal = patch.NormalSum.Normalized();
            if (patch.OnFirst.size() > kPointsOfAPatch)
                ThinOut(normal, patch.OnFirst, patch.OnSecond, Bodies.Base);
            found.push_back({ .Patch = {}, .FirstPart = patch.FirstPart, .SecondPart = patch.SecondPart });
            found.back().Patch.Normal = normal;
            for (JPH::uint i = 0; i < patch.OnFirst.size(); ++i)
                found.back().Patch.Points.push_back(PointAt(Bodies, patch.OnFirst[i], patch.OnSecond[i]));
        }
    }

private:
    struct Gathered
    {
        JPH::Vec3 FirstNormal;
        JPH::Vec3 NormalSum;
        JPH::SubShapeID FirstPart;
        JPH::SubShapeID SecondPart;
        JPH::ContactPoints OnFirst;
        JPH::ContactPoints OnSecond;
    };

    // None where the caller's predicate lets the two pass through each other.
    Gathered* FindOrAddPatch(const JPH::CollideShapeResult& hit, JPH::Vec3Arg normal)
    {
        const JPH::RVec3 middle = Bodies.Base + 0.5f * (hit.mContactPointOn1 + hit.mContactPointOn2);
        if (!World.Contacts.Allows(InFrontOfAPlane(Bodies.Opening, { Bodies.First, hit.mSubShapeID1, Bodies.Second,
                                                                hit.mSubShapeID2, middle, normal })))
            return nullptr;
        const float leastDot = World.System.GetPhysicsSettings().mContactNormalCosMaxDeltaRotation;
        const auto same = std::ranges::find_if(
            Patches, [&](const Gathered& patch) { return patch.FirstNormal.Dot(normal) >= leastDot; });
        if (same != Patches.end())
        {
            same->NormalSum += normal;
            return &*same;
        }
        Patches.push_back({ .FirstNormal = normal,
                            .NormalSum = normal,
                            .FirstPart = hit.mSubShapeID1,
                            .SecondPart = hit.mSubShapeID2,
                            .OnFirst = {},
                            .OnSecond = {} });
        return &Patches.back();
    }

    const PhysicsWorldImpl& World;
    const LinkedPair& Bodies;
    std::vector<Gathered> Patches;
};

void FindTouching(const PhysicsWorldImpl& world, const LinkedPair& pair, std::vector<FoundLinkContact>& found)
{
    const JPH::PhysicsSettings& physics = world.System.GetPhysicsSettings();
    JPH::CollideShapeSettings settings;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    settings.mMaxSeparationDistance = physics.mSpeculativeContactDistance;
    settings.mActiveEdgeMovementDirection = pair.FirstTravel - pair.SecondTravel;
    PatchCollector collector(world, pair);
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(pair.First, pair.Second, pair.FirstPose, pair.SecondPose, settings,
                                                     collector, {});
    collector.AddPatchesTo(found);
}

// Too fast for the distance the search looks ahead: the first meets the second somewhere along the step.
void FindMeetingAlongTheStep(const PhysicsWorldImpl& world, const LinkedPair& pair,
                             std::vector<FoundLinkContact>& found)
{
    const JPH::PhysicsSettings& physics = world.System.GetPhysicsSettings();
    const JPH::Vec3 travel = pair.FirstTravel - pair.SecondTravel;
    if (travel.Length() <= physics.mSpeculativeContactDistance)
        return;
    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    settings.mActiveEdgeMovementDirection = travel;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> closest;
    JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
        JPH::ShapeCast(pair.First.GetShape(), JPH::Vec3::sOne(), pair.FirstPose, travel), settings,
        pair.Second.GetShape(), JPH::Vec3::sOne(), {}, pair.SecondPose, {}, {}, closest);
    if (!closest.HadHit())
        return;
    const JPH::ShapeCastResult& hit = closest.mHit;
    const JPH::Vec3 onSecond = MiddleOf(hit, physics.mManifoldTolerance, pair.Base);
    const JPH::Vec3 onFirst = onSecond - hit.mFraction * travel;
    const JPH::Vec3 meetAt = onSecond + hit.mFraction * pair.SecondTravel;
    const JPH::Vec3 normal = hit.mPenetrationAxis.Normalized();
    const float slop = SlopOf(world);
    // Neither may have come to the place through the wall beside the opening.
    if (!MayTouchAt(pair, slop, onFirst, meetAt) || !MayTouchAt(pair, slop, onSecond, meetAt)
        || !world.Contacts.Allows(InFrontOfAPlane(pair.Opening, { pair.First, hit.mSubShapeID1, pair.Second,
                                                                  hit.mSubShapeID2, pair.Base + meetAt, normal })))
        return;
    found.push_back({ .Patch = {}, .FirstPart = hit.mSubShapeID1, .SecondPart = hit.mSubShapeID2 });
    found.back().Patch.Normal = normal;
    found.back().Patch.Points.push_back(PointAt(pair, onFirst, onSecond));
}
} // namespace

// Gravity is applied before the step moves anything, so what falls already goes that much further.
JPH::Vec3 TravelOf(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt)
{
    return (body.GetLinearVelocity() + VelocityFromGravity(system, body, dt)) * dt;
}

ContactParts InFrontOfAPlane(const BodyInOpening& opening, ContactParts parts)
{
    const Vec3d point = FromJphR(parts.Point);
    if (IsInFrontOf(opening.Exit.Frame, point))
        return parts;
    const Transform3f back = InverseRigidMapping(opening.Exit.Mapping);
    parts.Point = ToJphR(back.TransformPoint(point));
    parts.Normal = ToJph(back.Rotation.RotateVector(FromJph(parts.Normal)));
    return parts;
}

LinkedPair MakeLinkedPair(const PhysicsWorldImpl& world, const BodyInOpening& opening,
                          const BodyInOpening* secondOpening, JPH::Body& first, JPH::Body& second, float dt)
{
    const JPH::Quat turn = ToJph(opening.Exit.Mapping.Rotation);
    const JPH::RMat44 firstToSecond = JPH::RMat44::sRotationTranslation(turn, ToJphR(opening.Exit.Mapping.Position));
    const JPH::RVec3 base = firstToSecond * first.GetCenterOfMassPosition();
    return LinkedPair{
        .Opening = opening,
        .SecondOpening = secondOpening,
        .First = first,
        .Second = second,
        .FirstToSecond = firstToSecond,
        .Base = base,
        .FirstPose = JPH::Mat44::sRotation(turn * first.GetRotation()),
        .SecondPose = second.GetCenterOfMassTransform().PostTranslated(-base).ToMat44(),
        .FirstTravel = turn * TravelOf(world.System, first, dt),
        .SecondTravel = TravelOf(world.System, second, dt),
    };
}

void DetectLinkContacts(const PhysicsWorldImpl& world, const LinkedPair& pair, std::vector<FoundLinkContact>& found)
{
    const std::size_t before = found.size();
    FindTouching(world, pair, found);
    if (found.size() == before)
        FindMeetingAlongTheStep(world, pair, found);
}
