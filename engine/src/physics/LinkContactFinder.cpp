#include "LinkContactFinder.h"

#include "PhysicsWorldImpl.h"

#include <math/geometry/3d/AabbTransform.h>
#include <physics/LinkPath.h>

#include <Jolt/Physics/Body/BodyLockInterface.h>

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

JPH::Body* BodyOf(const PhysicsWorldImpl& world, PhysicsBodyId id)
{
    return world.System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(id));
}

Aabb3d BoundsOverStep(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt)
{
    JPH::AABox bounds = body.GetWorldSpaceBounds();
    JPH::AABox moved = bounds;
    moved.Translate(TravelOf(system, body, dt));
    bounds.Encapsulate(moved);
    return FromJph(bounds);
}

// Of a body or a constraint, for whatever is solved together with it. Zero for the backend's own.
template <typename Solved>
void SetPasses(Solved& solved, JPH::uint velocity, JPH::uint position)
{
    solved.SetNumVelocityStepsOverride(velocity);
    solved.SetNumPositionStepsOverride(position);
}
} // namespace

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
        contact.IsCurrent = false;
    std::optional<float> farthest;
    for (const BodyInOpening& through : InOpenings)
        CollectPairs(through, dt, farthest);
    const auto key = [](const Pair& pair) { return std::tuple(pair.Through, pair.Second.Value); };
    std::ranges::sort(Pairs, {}, key);
    const auto again = std::ranges::unique(Pairs, {}, key);
    Pairs.erase(again.begin(), again.end());
    for (const Pair& pair : Pairs)
        UpdateContactsOf(pair, dt);
    Pairs.clear();
    ReleaseLost();
    OrderContacts();
    GiveCrossedBodiesMorePasses();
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

void LinkContactFinder::CollectPairs(const BodyInOpening& through, float dt, std::optional<float>& farthest)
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

void LinkContactFinder::UpdateContactsOf(const Pair& pair, float dt)
{
    JPH::Body& first = *BodyOf(World, pair.Through->Body);
    JPH::Body& second = *BodyOf(World, pair.Second);
    if (!first.IsActive() && !second.IsActive())
    {
        KeepAsleep(pair);
        return;
    }
    const LinkedPair linked = MakeLinkedPair(World, *pair.Through, pair.SecondOpening, first, second, dt);
    Found.clear();
    DetectLinkContacts(World, linked, Found);
    for (const FoundLinkContact& found : Found)
        UpdateOrAddContact(linked, found, dt);
}

// The backend looks for no contacts between two that sleep either.
void LinkContactFinder::KeepAsleep(const Pair& pair)
{
    for (Contact& contact : Contacts)
        contact.IsCurrent |= contact.Second == pair.Second && contact.Through.Body == pair.Through->Body
            && contact.Through.At == pair.Through->At;
}

void LinkContactFinder::UpdateOrAddContact(const LinkedPair& pair, const FoundLinkContact& found, float dt)
{
    auto held = std::ranges::find_if(Contacts, [&](const Contact& contact) {
        return !contact.IsCurrent && contact.Through.Body == pair.Opening.Body
            && contact.Through.At == pair.Opening.At && contact.Second == FromJph(pair.Second.GetID())
            && contact.FirstPart == found.FirstPart && contact.SecondPart == found.SecondPart;
    });
    if (held == Contacts.end())
    {
        Contacts.push_back({ .Second = FromJph(pair.Second.GetID()),
                             .FirstPart = found.FirstPart,
                             .SecondPart = found.SecondPart,
                             .Backend = new LinkContact(pair.First, pair.Second, World.System) });
        World.System.AddConstraint(Contacts.back().Backend);
        held = std::prev(Contacts.end());
    }
    held->Through = pair.Opening;
    held->IsCurrent = held->Stepped = true;
    const auto combined = [&](auto combine) {
        return combine(pair.First, found.FirstPart, pair.Second, found.SecondPart);
    };
    LinkContactPatch patch = found.Patch;
    patch.Friction = combined(World.System.GetCombineFriction());
    patch.Restitution = combined(World.System.GetCombineRestitution());
    held->Backend->Update(patch, pair.FirstToSecond, dt);
}

void LinkContactFinder::Release(const Contact& contact)
{
    World.System.RemoveConstraint(contact.Backend);
    World.WakePair(contact.Through.Body, contact.Second);
}

void LinkContactFinder::ReleaseLost()
{
    std::erase_if(Contacts, [this](const Contact& contact) {
        if (!contact.IsCurrent)
            Release(contact);
        return !contact.IsCurrent;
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

void LinkContactFinder::GiveCrossedBodiesMorePasses()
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
        GivenMorePasses.push_back(now.Body);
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
    for (const PhysicsBodyId body : GivenMorePasses)
        SetPasses(*BodyOf(World, body)->GetMotionProperties(), 0, 0);
    GivenMorePasses.clear();
    LastInOpenings.swap(InOpenings);
    InOpenings.clear();
}

void LinkContactFinder::Report(const Contact& contact) const
{
    const JPH::Body& first = *contact.Backend->GetBody1();
    const JPH::Body& second = *contact.Backend->GetBody2();
    if (!World.Contacts.ReportsEither(first, second))
        return;
    World.Contacts.Record(InFrontOfAPlane(contact.Through, { first, contact.FirstPart, second, contact.SecondPart,
                                                    contact.Backend->GetMiddle(), contact.Backend->GetNormal() }),
                       { .Touches = contact.Backend->Touched(), .Impulse = contact.Backend->AppliedImpulse() });
}
