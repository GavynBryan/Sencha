#include "BodyContactListener.h"

#include "HitSource.h"
#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>

#include <algorithm>
#include <compare>
#include <type_traits>
#include <utility>

static_assert(std::is_same_v<decltype(PhysicsWorldImpl::Jobs), JPH::JobSystemSingleThreaded>,
              "the callbacks gather into one unguarded list and call one predicate");

namespace
{
// Total over every bit pattern, so a list of contacts has one order whatever it holds.
std::strong_ordering Order(const Vec3d& a, const Vec3d& b)
{
    if (const std::strong_ordering x = std::strong_order(a.X, b.X); x != 0)
        return x;
    if (const std::strong_ordering y = std::strong_order(a.Y, b.Y); y != 0)
        return y;
    return std::strong_order(a.Z, b.Z);
}

bool EventPrecedes(const ContactEvent& a, const ContactEvent& b)
{
    const BodyContact& left = a.Contact;
    const BodyContact& right = b.Contact;
    if (const auto first = left.FirstEntity <=> right.FirstEntity; first != 0)
        return first < 0;
    if (const auto second = left.SecondEntity <=> right.SecondEntity; second != 0)
        return second < 0;
    if (const auto point = Order(left.Point, right.Point); point != 0)
        return point < 0;
    return std::pair(left.FirstBody.Value, left.SecondBody.Value)
        < std::pair(right.FirstBody.Value, right.SecondBody.Value);
}

BodyContact MakeBodyContact(const PhysicsWorldImpl& world, const ContactParts& parts)
{
    const TriangleSource first = SourceOfHit(world, parts.Body1, parts.Part1);
    const TriangleSource second = SourceOfHit(world, parts.Body2, parts.Part2);
    BodyContact contact{
        .FirstEntity = first.Entity,
        .SecondEntity = second.Entity,
        .FirstBody = FromJph(parts.Body1.GetID()),
        .SecondBody = FromJph(parts.Body2.GetID()),
        .Point = FromJphR(parts.Point),
        .Normal = FromJph(parts.Normal),
        .FirstSurfaceKind = first.Surface.Kind,
        .SecondSurfaceKind = second.Surface.Kind,
    };
    if (std::pair(contact.SecondEntity, contact.SecondBody.Value)
        < std::pair(contact.FirstEntity, contact.FirstBody.Value))
    {
        std::swap(contact.FirstEntity, contact.SecondEntity);
        std::swap(contact.FirstBody, contact.SecondBody);
        std::swap(contact.FirstSurfaceKind, contact.SecondSurfaceKind);
        contact.Normal = -contact.Normal;
    }
    return contact;
}

// The backend's own test for casting a body along its step (PhysicsSettings::mLinearCastThreshold).
bool IsSweptThisStep(const JPH::Body& body, float stepSeconds, const JPH::PhysicsSettings& settings)
{
    if (!body.IsDynamic() || body.GetMotionProperties()->GetMotionQuality() != JPH::EMotionQuality::LinearCast)
        return false;
    return (body.GetLinearVelocity() * stepSeconds).LengthSq()
        > JPH::Square(settings.mLinearCastThreshold * body.GetShape()->GetInnerRadius());
}

// Both take the normal from body 1 to body 2 and are positive while the bodies close.
float ClosingSpeed(const JPH::Body& body1, const JPH::Body& body2, JPH::Vec3Arg normal)
{
    return (body1.GetLinearVelocity() - body2.GetLinearVelocity()).Dot(normal);
}

float ClosingSpeedAt(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg point, JPH::Vec3Arg normal)
{
    return (body1.GetPointVelocity(point) - body2.GetPointVelocity(point)).Dot(normal);
}

// A swept body still stands where its step began, metres short of the contact, so
// the contact's lever arm about it is unknown: it is struck through its centre.
ContactStrength EstimateSweptContact(const JPH::Body& body1, const JPH::Body& body2,
                                     const JPH::ContactManifold& manifold, const JPH::ContactSettings& settings,
                                     const JPH::PhysicsSettings& physics, float stepSeconds)
{
    const float closing = ClosingSpeed(body1, body2, manifold.mWorldSpaceNormal);
    if (manifold.mPenetrationDepth < 0.0f && closing * stepSeconds <= -manifold.mPenetrationDepth)
        return {};
    const float bounce = closing > physics.mMinVelocityForRestitution ? settings.mCombinedRestitution : 0.0f;
    return { .Touches = true,
             .Impulse = std::max(closing, 0.0f) * (1.0f + bounce) / (InverseMass(body1) + InverseMass(body2)) };
}

ContactStrength EstimateContact(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                                const JPH::ContactSettings& settings, const JPH::PhysicsSettings& physics,
                                float stepSeconds)
{
    if (IsSweptThisStep(body1, stepSeconds, physics) || IsSweptThisStep(body2, stepSeconds, physics))
        return EstimateSweptContact(body1, body2, manifold, settings, physics, stepSeconds);

    bool touches = false;
    for (JPH::uint point = 0; point < manifold.mRelativeContactPointsOn1.size() && !touches; ++point)
    {
        const JPH::RVec3 on1 = manifold.GetWorldSpaceContactPointOn1(point);
        const JPH::RVec3 on2 = manifold.GetWorldSpaceContactPointOn2(point);
        const float gap = JPH::Vec3(on2 - on1).Dot(manifold.mWorldSpaceNormal);
        touches = gap <= 0.0f || ClosingSpeedAt(body1, body2, on1, manifold.mWorldSpaceNormal) * stepSeconds > gap;
    }
    if (!touches)
        return {};

    JPH::CollisionEstimationResult response;
    JPH::EstimateCollisionResponse(body1, body2, manifold, response, settings.mCombinedFriction,
                                   settings.mCombinedRestitution, physics.mMinVelocityForRestitution);
    ContactStrength estimate{ .Touches = true };
    for (const JPH::CollisionEstimationResult::Impulse& impulse : response.mImpulses)
        estimate.Impulse += impulse.mContactImpulse;
    return estimate;
}

JPH::RVec3 CentreOf(const JPH::ContactManifold& manifold)
{
    JPH::Vec3 sum = JPH::Vec3::sZero();
    for (JPH::uint point = 0; point < manifold.mRelativeContactPointsOn1.size(); ++point)
        sum += 0.5f * (manifold.mRelativeContactPointsOn1[point] + manifold.mRelativeContactPointsOn2[point]);
    return manifold.mBaseOffset + sum / static_cast<float>(manifold.mRelativeContactPointsOn1.size());
}
} // namespace

BodyContactListener::BodyContactListener(const PhysicsWorldImpl& world)
    : World(world)
{
}

void BodyContactListener::SetReports(PhysicsBodyId body, bool reports)
{
    const std::size_t index = ToJph(body).GetIndex();
    if (reports && index >= Reporting.size())
        Reporting.resize(index + 1);
    if (reports)
        Reporting[index] = body;
    else if (Reports(body))
        Reporting[index] = PhysicsBodyId{};
}

bool BodyContactListener::Reports(PhysicsBodyId body) const
{
    const std::size_t index = ToJph(body).GetIndex();
    return index < Reporting.size() && Reporting[index] == body;
}

bool BodyContactListener::ReportsEither(const JPH::Body& body1, const JPH::Body& body2) const
{
    return Reports(FromJph(body1.GetID())) || Reports(FromJph(body2.GetID()));
}

bool BodyContactListener::SamePair(const PairContact& a, const PairContact& b)
{
    return a.LowerBody == b.LowerBody && a.HigherBody == b.HigherBody;
}

bool BodyContactListener::PairPrecedes(const PairContact& a, const PairContact& b)
{
    return std::pair(a.LowerBody.Value, a.HigherBody.Value) < std::pair(b.LowerBody.Value, b.HigherBody.Value);
}

void BodyContactListener::BeginStep(float collisionStepSeconds)
{
    StepSeconds = collisionStepSeconds;
    Seen.clear();
    Published.clear();
    const JPH::BodyLockInterfaceNoLock& bodies = World.System.GetBodyLockInterfaceNoLock();
    for (PairContact& pair : Touching)
    {
        const JPH::Body* lower = bodies.TryGetBody(ToJph(pair.LowerBody));
        const JPH::Body* higher = bodies.TryGetBody(ToJph(pair.HigherBody));
        const bool looksForContacts = StepSeconds > 0.0f && lower != nullptr && higher != nullptr
            && (lower->IsActive() || higher->IsActive());
        pair.EndsUnlessSeen = lower == nullptr || higher == nullptr || looksForContacts
            || (!Reports(pair.LowerBody) && !Reports(pair.HigherBody));
    }
}

JPH::ValidateResult BodyContactListener::OnContactValidate(const JPH::Body& body1, const JPH::Body& body2,
                                                           JPH::RVec3Arg baseOffset,
                                                           const JPH::CollideShapeResult& result)
{
    if (body1.IsSensor() || body2.IsSensor())
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    const bool atAnOpening = IsMovingAtAnOpening(body1, body2);
    if (!Predicate && !atAnOpening)
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    const JPH::RVec3 point = baseOffset + 0.5f * (result.mContactPointOn1 + result.mContactPointOn2);
    if (atAnOpening && World.PairFilters.AreApartAt(FromJph(body1.GetID()), FromJph(body2.GetID()), FromJphR(point)))
        return JPH::ValidateResult::RejectContact;
    const bool allowed = Allows({ body1, result.mSubShapeID1, body2, result.mSubShapeID2, point,
                                  result.mPenetrationAxis.Normalized() });
    return allowed ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
}

bool BodyContactListener::Allows(const ContactParts& parts) const
{
    return !Predicate || Predicate(MakeBodyContact(World, parts));
}

void BodyContactListener::OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
                                         const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
{
    Gather(body1, body2, manifold, settings);
    TakeGravityOutOfBounce(body1, body2, manifold, settings);
}

void BodyContactListener::OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2,
                                             const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
{
    Gather(body1, body2, manifold, settings);
    TakeGravityOutOfBounce(body1, body2, manifold, settings);
}

// After Gather: the impulse it reports is estimated from the authored restitution, whichever way a body falls.
void BodyContactListener::TakeGravityOutOfBounce(const JPH::Body& body1, const JPH::Body& body2,
                                                 const JPH::ContactManifold& manifold,
                                                 JPH::ContactSettings& settings) const
{
    if (!settings.mIsSensor && settings.mCombinedRestitution > 0.0f)
        settings.mCombinedRestitution =
            World.Gravities.RestitutionOf(body1, body2, manifold, settings.mCombinedRestitution, StepSeconds);
}

// Began and Persisted are decided here from Touching, not by which callback ran: the
// backend calls a contact new after a sleep and whenever the parts touching change.
void BodyContactListener::Gather(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                                 const JPH::ContactSettings& settings)
{
    if (settings.mIsSensor || !ReportsEither(body1, body2))
        return;
    const ContactParts parts{ body1, manifold.mSubShapeID1, body2, manifold.mSubShapeID2, CentreOf(manifold),
                              manifold.mWorldSpaceNormal };
    Record(parts, EstimateContact(body1, body2, manifold, settings, World.System.GetPhysicsSettings(), StepSeconds));
}

void BodyContactListener::Record(const ContactParts& parts, const ContactStrength& strength)
{
    const std::uint32_t id1 = FromJph(parts.Body1.GetID()).Value;
    const std::uint32_t id2 = FromJph(parts.Body2.GetID()).Value;
    Seen.push_back(PairContact{
        .LowerBody = PhysicsBodyId{ std::min(id1, id2) },
        .HigherBody = PhysicsBodyId{ std::max(id1, id2) },
        .Contact = MakeBodyContact(World, parts),
        .Impulse = strength.Impulse,
        .Touches = strength.Touches,
    });
}

void BodyContactListener::KeepStrongestOfEachPair()
{
    std::ranges::sort(Seen, [](const PairContact& a, const PairContact& b) {
        if (!SamePair(a, b))
            return PairPrecedes(a, b);
        if (a.Touches != b.Touches)
            return a.Touches;
        if (const auto impulse = std::strong_order(a.Impulse, b.Impulse); impulse != 0)
            return impulse > 0;
        return Order(a.Contact.Point, b.Contact.Point) < 0;
    });
    const auto weaker = std::ranges::unique(Seen, SamePair);
    Seen.erase(weaker.begin(), weaker.end());
}

void BodyContactListener::EndStep()
{
    KeepStrongestOfEachPair();
    NextTouching.clear();
    const auto publish = [this](const PairContact& pair, ContactTransition transition, float impulse) {
        Published.push_back(ContactEvent{ pair.Contact, transition, impulse });
    };
    const auto unseen = [&](const PairContact& pair) {
        if (pair.EndsUnlessSeen)
            publish(pair, ContactTransition::Ended, 0.0f);
        else
            NextTouching.push_back(pair);
    };

    std::size_t next = 0;
    for (const PairContact& seen : Seen)
    {
        while (next < Touching.size() && PairPrecedes(Touching[next], seen))
            unseen(Touching[next++]);
        const bool wasTouching = next < Touching.size() && SamePair(Touching[next], seen);
        if (wasTouching)
            ++next;
        else if (!seen.Touches)
            continue;
        publish(seen, wasTouching ? ContactTransition::Persisted : ContactTransition::Began, seen.Impulse);
        NextTouching.push_back(seen);
    }
    while (next < Touching.size())
        unseen(Touching[next++]);

    Touching.swap(NextTouching);
    std::ranges::sort(Published, EventPrecedes);
}
