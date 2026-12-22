#include "LinkContactFinder.h"

#include "PhysicsWorldImpl.h"

#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/RigidMapping.h>
#include <physics/LinkPath.h>

#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/ManifoldBetweenTwoFaces.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>
#include <cassert>
#include <tuple>
#include <utility>

namespace
{
// Where contacts change from one kind to the other they start from no impulse, so a stack has to be worked out
// anew in one step. Against the backend's 10 and 2.
constexpr JPH::uint kVelocityPassesAfterCrossing = 30;
constexpr JPH::uint kPositionPassesAfterCrossing = 4;

// The most points a patch gathers before it is thinned out, so that one more face always fits.
constexpr std::size_t kMostGatheredPoints = 32;
constexpr std::size_t kPointsOfAPatch = 4;

JPH::Body* BodyOf(const PhysicsWorldImpl& world, PhysicsBodyId id)
{
    return world.System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(id));
}

// Gravity is applied before the step moves anything, so what falls already goes that much further.
JPH::Vec3 TravelOf(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt)
{
    const JPH::Vec3 velocity = body.GetLinearVelocity();
    if (!body.IsDynamic())
        return velocity * dt;
    return (velocity + system.GetGravity() * (body.GetMotionProperties()->GetGravityFactor() * dt)) * dt;
}

Aabb3d BoundsOverStep(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt)
{
    JPH::AABox bounds = body.GetWorldSpaceBounds();
    JPH::AABox moved = bounds;
    moved.Translate(TravelOf(system, body, dt));
    bounds.Encapsulate(moved);
    return FromJph(bounds);
}

// Of what touches at the plane, only what is inside the rectangle comes through it. Two bodies that rest against
// the wall beside each end may each sink `sunk` into it, so that near the plane counts as at it.
bool PassesOpening(const ApertureFrame& frame, const Vec3d& onFirst, const Vec3d& onSecond, float sunk)
{
    const float first = ApertureSignedDistance(frame, onFirst);
    const float second = ApertureSignedDistance(frame, onSecond);
    if (first * second < 0.0f)
        return CrossAperture(frame, onFirst, onSecond, sunk).has_value();
    const bool isFirstNearer = std::abs(first) < std::abs(second);
    return std::abs(isFirstNearer ? first : second) >= sunk
        || InsideApertureRectangle(frame, ApertureCoordinates(frame, isFirstNearer ? onFirst : onSecond), sunk);
}

bool IsInFrontOf(const ApertureFrame& frame, const Vec3d& point)
{
    return ApertureSignedDistance(frame, point) >= -ApertureTolerance::CollisionCut;
}

// What two that stand in the two ends touch behind the far plane, they touch in front of the near one.
MeetingParts WhereItIs(const BodyInOpening& through, MeetingParts parts)
{
    const Vec3d point = FromJphR(parts.Point);
    if (IsInFrontOf(through.Exit.Frame, point))
        return parts;
    const Transform3f back = InverseRigidMapping(through.Exit.Mapping);
    parts.Point = ToJphR(back.TransformPoint(point));
    parts.Normal = ToJph(back.Rotation.RotateVector(FromJph(parts.Normal)));
    return parts;
}

// Of a body or a constraint, for whatever is solved together with it. Zero for the backend's own.
template <typename Solved>
void SetPasses(Solved& solved, JPH::uint velocity, JPH::uint position)
{
    solved.SetNumVelocityStepsOverride(velocity);
    solved.SetNumPositionStepsOverride(position);
}

void ThinOut(JPH::Vec3Arg normal, JPH::ContactPoints& onFirst, JPH::ContactPoints& onSecond,
             [[maybe_unused]] JPH::RVec3Arg base)
{
    JPH::PruneContactPoints(normal, onFirst, onSecond JPH_IF_DEBUG_RENDERER(, base));
}
// The cast's own point may be a corner of two faces that meet flat, and one push there would spin both.
JPH::Vec3 MiddleOf(const JPH::ShapeCastResult& hit, float flat, [[maybe_unused]] JPH::RVec3Arg base)
{
    JPH::ContactPoints onFirst;
    JPH::ContactPoints onSecond;
    JPH::ManifoldBetweenTwoFaces(hit.mContactPointOn1, hit.mContactPointOn2, hit.mPenetrationAxis, flat,
                                 hit.mShape1Face, hit.mShape2Face, onFirst, onSecond JPH_IF_DEBUG_RENDERER(, base));
    JPH::Vec3 sum = JPH::Vec3::sZero();
    for (JPH::uint i = 0; i < onFirst.size(); ++i)
        sum += 0.5f * (onFirst[i] + onSecond[i]);
    return sum / static_cast<float>(onFirst.size());
}
} // namespace

struct LinkContactFinder::Meeting
{
    const BodyInOpening& Through;
    const BodyInOpening* SecondOpening;
    JPH::Body& First;
    JPH::Body& Second;
    float Sunk;
    JPH::RMat44 FirstToSecond;
    // The first's centre of mass where the link puts it. The poses and points of the search are from here.
    JPH::RVec3 Base;
    JPH::Mat44 FirstPose;
    JPH::Mat44 SecondPose;
    JPH::Vec3 FirstTravel;
    JPH::Vec3 SecondTravel;
    float Seconds; // of the step

    [[nodiscard]] bool IsBetweenTheEnds() const
    {
        return SecondOpening != nullptr && SecondOpening->At == OtherEnd(Through.At);
    }

    // Whether the link lets them touch where the one has `onFirst` and the other `onSecond`.
    [[nodiscard]] bool LetsTouch(JPH::Vec3Arg onFirst, JPH::Vec3Arg onSecond) const
    {
        const Vec3d second = FromJphR(Base + onSecond);
        if (!PassesOpening(Through.Exit.Frame, FromJphR(Base + onFirst), second, Sunk))
            return false;
        if (IsBetweenTheEnds())
            return true;
        return IsInFrontOf(Through.Exit.Frame, second)
            && (SecondOpening == nullptr || IsInFrontOf(SecondOpening->Entry, second));
    }

    [[nodiscard]] LinkContactPatch::Point PointAt(JPH::Vec3Arg onFirst, JPH::Vec3Arg onSecond) const
    {
        return { .OnFirst = FirstPose.InversedRotationTranslation() * onFirst,
                 .OnSecond = SecondPose.InversedRotationTranslation() * onSecond };
    }
};

// Gathers what touches or is about to into flat patches, as the backend does between two bodies in one space.
class LinkContactFinder::PatchCollector final : public JPH::CollideShapeCollector
{
public:
    PatchCollector(const PhysicsWorldImpl& world, const Meeting& meeting)
        : World(world)
        , Between(meeting)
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
                                     onSecond JPH_IF_DEBUG_RENDERER(, Between.Base));
        const JPH::Vec3 normal = hit.mPenetrationAxis.Normalized();
        Gathered* patch = nullptr;
        for (JPH::uint i = 0; i < onFirst.size(); ++i)
        {
            if (!Between.LetsTouch(onFirst[i], onSecond[i]))
                continue;
            if (patch == nullptr && (patch = PatchFor(hit, normal)) == nullptr)
                return;
            patch->OnFirst.push_back(onFirst[i]);
            patch->OnSecond.push_back(onSecond[i]);
        }
        if (patch != nullptr && patch->OnFirst.size() > kMostGatheredPoints)
            ThinOut(patch->FirstNormal, patch->OnFirst, patch->OnSecond, Between.Base);
    }

    void Take(std::vector<FoundPatch>& found)
    {
        for (Gathered& patch : Patches)
        {
            const JPH::Vec3 normal = patch.NormalSum.Normalized();
            if (patch.OnFirst.size() > kPointsOfAPatch)
                ThinOut(normal, patch.OnFirst, patch.OnSecond, Between.Base);
            found.push_back({ .Shape = {}, .FirstPart = patch.FirstPart, .SecondPart = patch.SecondPart });
            found.back().Shape.Normal = normal;
            for (JPH::uint i = 0; i < patch.OnFirst.size(); ++i)
                found.back().Shape.Points.push_back(Between.PointAt(patch.OnFirst[i], patch.OnSecond[i]));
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
    Gathered* PatchFor(const JPH::CollideShapeResult& hit, JPH::Vec3Arg normal)
    {
        const JPH::RVec3 middle = Between.Base + 0.5f * (hit.mContactPointOn1 + hit.mContactPointOn2);
        if (!World.Contacts.Allows(WhereItIs(Between.Through, { Between.First, hit.mSubShapeID1, Between.Second,
                                                                hit.mSubShapeID2, middle, normal })))
            return nullptr;
        const float flat = World.System.GetPhysicsSettings().mContactNormalCosMaxDeltaRotation;
        const auto same = std::ranges::find_if(
            Patches, [&](const Gathered& patch) { return patch.FirstNormal.Dot(normal) >= flat; });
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
    const Meeting& Between;
    std::vector<Gathered> Patches;
};

LinkContactFinder::LinkContactFinder(PhysicsWorldImpl& world)
    : World(world)
{
}

void LinkContactFinder::SetBodiesInOpenings(std::span<const BodyInOpening> bodies)
{
    InOpenings.assign(bodies.begin(), bodies.end());
}

const BodyInOpening* LinkContactFinder::OpeningOf(PhysicsBodyId body) const
{
    const auto found = std::ranges::find(InOpenings, body, &BodyInOpening::Body);
    return found != InOpenings.end() ? &*found : nullptr;
}

void LinkContactFinder::Forget(PhysicsBodyId body)
{
    std::erase_if(InOpenings, [body](const BodyInOpening& opening) { return opening.Body == body; });
    std::erase_if(Contacts, [&](const Contact& contact) {
        const bool touches = contact.Through.Body == body || contact.Second == body;
        if (touches)
            Release(contact);
        return touches;
    });
}

void LinkContactFinder::BeforeStep(float dt, [[maybe_unused]] int collisionSteps)
{
    if ((InOpenings.empty() && Contacts.empty()) || dt <= 0.0f)
        return;
    assert(collisionSteps == 1 && "contacts through a link are looked for once an update, before its one step");
    for (Contact& contact : Contacts)
        contact.Found = false;
    Pairs.clear();
    std::optional<float> farthest;
    for (const BodyInOpening& through : InOpenings)
        PairWhatReachesThrough(through, dt, farthest);
    const auto key = [](const Pair& pair) { return std::tuple(pair.Through, pair.Second.Value); };
    std::ranges::sort(Pairs, {}, key);
    const auto again = std::ranges::unique(Pairs, {}, key);
    Pairs.erase(again.begin(), again.end());
    for (const Pair& pair : Pairs)
        Meet(pair, dt);
    ReleaseLost();
    OrderContacts();
    SolveCrossedHarder();
}

// How far anything awake goes in the step: as far away as something may come from to meet what sticks out.
float LinkContactFinder::FarthestTravel(float dt) const
{
    const JPH::BodyID* const awake = World.System.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
    const JPH::uint32 count = World.System.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    float farthest = 0.0f;
    for (const JPH::BodyID id : std::span(awake, count))
        farthest = std::max(farthest, TravelOf(World.System, *BodyOf(World, FromJph(id)), dt).Length());
    return farthest;
}

void LinkContactFinder::PairWhatReachesThrough(const BodyInOpening& through, float dt, std::optional<float>& farthest)
{
    const JPH::Body* const first = BodyOf(World, through.Body);
    if (first == nullptr)
        return;
    const JPH::PhysicsSettings& settings = World.System.GetPhysicsSettings();
    const float ahead = settings.mSpeculativeContactDistance;
    const Aabb3d bounds = BoundsOverStep(World.System, *first, dt);
    if (!BoxTouchesAperture(through.Entry, bounds, ahead, settings.mPenetrationSlop))
        return;
    if (!farthest)
        farthest = FarthestTravel(dt);
    JPH::AABox carried = ToJph(TransformAabb(bounds, through.Exit.Mapping.ToMat4()));
    carried.ExpandBy(JPH::Vec3::sReplicate(ahead));
    JPH::AABox around = carried;
    around.ExpandBy(JPH::Vec3::sReplicate(*farthest));
    for (const JPH::BodyID id : World.BodiesInBox(around, MovingLayersOnly{}))
    {
        const JPH::Body& second = *BodyOf(World, FromJph(id));
        if (MayMeet(*first, second) && carried.Overlaps(ToJph(BoundsOverStep(World.System, second, dt))))
            AddPair(through, FromJph(id));
    }
}

bool LinkContactFinder::MayMeet(const JPH::Body& first, const JPH::Body& second) const
{
    return &first != &second && !second.IsStatic() && !second.IsSensor()
        && FiltersMeet(CollisionOf(first.GetCollisionGroup()), CollisionOf(second.GetCollisionGroup()))
        && !World.PairFilters.Excludes(FromJph(first.GetID()), FromJph(second.GetID()));
}

// Two in one end already meet behind it as they do in front. Of two in the two ends the one at side A is taken
// through, whichever was found from which.
void LinkContactFinder::AddPair(const BodyInOpening& through, PhysicsBodyId second)
{
    const BodyInOpening* const opening = OpeningOf(second);
    if (opening != nullptr && opening->At == through.At)
        return;
    const bool betweenTheEnds = opening != nullptr && opening->At == OtherEnd(through.At);
    if (betweenTheEnds && through.At.Side == DockSide::B)
        Pairs.push_back({ .Through = opening, .Second = through.Body, .SecondOpening = &through });
    else
        Pairs.push_back({ .Through = &through, .Second = second, .SecondOpening = opening });
}

void LinkContactFinder::Meet(const Pair& pair, float dt)
{
    JPH::Body& first = *BodyOf(World, pair.Through->Body);
    JPH::Body& second = *BodyOf(World, pair.Second);
    if (!first.IsActive() && !second.IsActive())
    {
        KeepAsleep(pair);
        return;
    }
    const Transform3f& mapping = pair.Through->Exit.Mapping;
    const JPH::RMat44 firstToSecond =
        JPH::RMat44::sRotationTranslation(ToJph(mapping.Rotation), ToJphR(mapping.Position));
    const JPH::RVec3 base = firstToSecond * first.GetCenterOfMassPosition();
    const Meeting meeting{
        .Through = *pair.Through,
        .SecondOpening = pair.SecondOpening,
        .First = first,
        .Second = second,
        .Sunk = World.System.GetPhysicsSettings().mPenetrationSlop,
        .FirstToSecond = firstToSecond,
        .Base = base,
        .FirstPose = JPH::Mat44::sRotation(ToJph(mapping.Rotation) * first.GetRotation()),
        .SecondPose = second.GetCenterOfMassTransform().PostTranslated(-base).ToMat44(),
        .FirstTravel = firstToSecond.Multiply3x3(TravelOf(World.System, first, dt)),
        .SecondTravel = TravelOf(World.System, second, dt),
        .Seconds = dt,
    };
    Patches.clear();
    FindPatches(meeting);
    if (Patches.empty())
        CastForPatch(meeting);
    for (const FoundPatch& patch : Patches)
        Hold(meeting, patch);
}

// The backend looks for no contacts between two that sleep either.
void LinkContactFinder::KeepAsleep(const Pair& pair)
{
    for (Contact& contact : Contacts)
        contact.Found |= contact.Second == pair.Second && contact.Through.Body == pair.Through->Body
            && contact.Through.At == pair.Through->At;
}

void LinkContactFinder::FindPatches(const Meeting& meeting)
{
    const JPH::PhysicsSettings& physics = World.System.GetPhysicsSettings();
    JPH::CollideShapeSettings settings;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    settings.mMaxSeparationDistance = physics.mSpeculativeContactDistance;
    settings.mActiveEdgeMovementDirection = meeting.FirstTravel - meeting.SecondTravel;
    PatchCollector collector(World, meeting);
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(meeting.First, meeting.Second, meeting.FirstPose,
                                                     meeting.SecondPose, settings, collector, {});
    collector.Take(Patches);
}

// Too fast for the distance the search looks ahead: the first meets the second somewhere along the step.
void LinkContactFinder::CastForPatch(const Meeting& meeting)
{
    const JPH::Vec3 travel = meeting.FirstTravel - meeting.SecondTravel;
    if (travel.Length() <= World.System.GetPhysicsSettings().mSpeculativeContactDistance)
        return;
    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    settings.mActiveEdgeMovementDirection = travel;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> closest;
    JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
        JPH::ShapeCast(meeting.First.GetShape(), JPH::Vec3::sOne(), meeting.FirstPose, travel), settings,
        meeting.Second.GetShape(), JPH::Vec3::sOne(), {}, meeting.SecondPose, {}, {}, closest);
    if (!closest.HadHit())
        return;
    const JPH::ShapeCastResult& hit = closest.mHit;
    const JPH::Vec3 onSecond = MiddleOf(hit, World.System.GetPhysicsSettings().mManifoldTolerance, meeting.Base);
    const JPH::Vec3 onFirst = onSecond - hit.mFraction * travel;
    const JPH::Vec3 meetAt = onSecond + hit.mFraction * meeting.SecondTravel;
    const JPH::Vec3 normal = hit.mPenetrationAxis.Normalized();
    if (!meeting.LetsTouch(onFirst, meetAt)
        || !World.Contacts.Allows(WhereItIs(meeting.Through, { meeting.First, hit.mSubShapeID1, meeting.Second,
                                                               hit.mSubShapeID2, meeting.Base + meetAt, normal })))
        return;
    Patches.push_back({ .Shape = {}, .FirstPart = hit.mSubShapeID1, .SecondPart = hit.mSubShapeID2 });
    Patches.back().Shape.Normal = normal;
    Patches.back().Shape.Points.push_back(meeting.PointAt(onFirst, onSecond));
}

void LinkContactFinder::Hold(const Meeting& meeting, const FoundPatch& patch)
{
    auto held = std::ranges::find_if(Contacts, [&](const Contact& contact) {
        return !contact.Found && contact.Through.Body == meeting.Through.Body
            && contact.Through.At == meeting.Through.At && contact.Second == FromJph(meeting.Second.GetID())
            && contact.FirstPart == patch.FirstPart && contact.SecondPart == patch.SecondPart;
    });
    if (held == Contacts.end())
    {
        Contacts.push_back({ .Second = FromJph(meeting.Second.GetID()),
                             .FirstPart = patch.FirstPart,
                             .SecondPart = patch.SecondPart,
                             .Backend = new LinkContact(meeting.First, meeting.Second, World.System) });
        World.System.AddConstraint(Contacts.back().Backend);
        held = std::prev(Contacts.end());
    }
    held->Through = meeting.Through;
    held->Found = held->Stepped = true;
    const auto combined = [&](auto combine) {
        return combine(meeting.First, patch.FirstPart, meeting.Second, patch.SecondPart);
    };
    LinkContactPatch shape = patch.Shape;
    shape.Friction = combined(World.System.GetCombineFriction());
    shape.Restitution = combined(World.System.GetCombineRestitution());
    held->Backend->Update(shape, meeting.FirstToSecond, meeting.Seconds);
}

void LinkContactFinder::Release(const Contact& contact)
{
    World.System.RemoveConstraint(contact.Backend);
    World.WakePair(contact.Through.Body, contact.Second);
}

void LinkContactFinder::ReleaseLost()
{
    std::erase_if(Contacts, [this](const Contact& contact) {
        if (!contact.Found)
            Release(contact);
        return !contact.Found;
    });
}

// By what they are between and not by when each was made, so the step is the same however they came about.
void LinkContactFinder::OrderContacts()
{
    std::ranges::sort(Contacts, {}, [](const Contact& contact) {
        return std::tuple(contact.Through.Body.Value, contact.Second.Value, contact.Through.At.Link.Value,
                          contact.Through.At.Side, contact.FirstPart.GetValue(), contact.SecondPart.GetValue());
    });
    uint32_t priority = kFirstLinkContactPriority;
    for (const Contact& contact : Contacts)
        contact.Backend->SetConstraintPriority(priority++);
}

void LinkContactFinder::SolveCrossedHarder()
{
    for (const BodyInOpening& now : InOpenings)
    {
        const bool crossed = std::ranges::any_of(LastInOpenings, [&](const BodyInOpening& last) {
            return last.Body == now.Body && last.At == OtherEnd(now.At);
        });
        if (!crossed)
            continue;
        SetPasses(*BodyOf(World, now.Body)->GetMotionProperties(), kVelocityPassesAfterCrossing,
                  kPositionPassesAfterCrossing);
        SolvedHarder.push_back(now.Body);
        for (const Contact& contact : Contacts)
            if (contact.Through.Body == now.Body || contact.Second == now.Body)
                SetPasses(*contact.Backend, kVelocityPassesAfterCrossing, kPositionPassesAfterCrossing);
    }
}

void LinkContactFinder::AfterStep()
{
    for (Contact& contact : Contacts)
    {
        if (std::exchange(contact.Stepped, false))
            Report(contact);
        SetPasses(*contact.Backend, 0, 0);
    }
    for (const PhysicsBodyId body : SolvedHarder)
        SetPasses(*BodyOf(World, body)->GetMotionProperties(), 0, 0);
    SolvedHarder.clear();
    LastInOpenings.swap(InOpenings);
    InOpenings.clear();
}

void LinkContactFinder::Report(const Contact& contact) const
{
    const JPH::Body& first = *contact.Backend->GetBody1();
    const JPH::Body& second = *contact.Backend->GetBody2();
    if (!World.Contacts.ReportsEither(first, second))
        return;
    World.Contacts.See(WhereItIs(contact.Through, { first, contact.FirstPart, second, contact.SecondPart,
                                                    contact.Backend->GetMiddle(), contact.Backend->GetNormal() }),
                       { .Touches = contact.Backend->Touched(), .Impulse = contact.Backend->AppliedImpulse() });
}
