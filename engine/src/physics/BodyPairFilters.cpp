#include "BodyPairFilters.h"

#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <math/geometry/3d/ApertureFrame.h>

#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>

namespace
{
uint32_t IdOf(const BodyPairFilter::Exclusion& held)
{
    return held.Other.Value;
}

// Nothing asks for the pairs of a body that moving bodies pass through.
bool HasChannelsToSay(const JPH::Body& body)
{
    const BodyMotion kind = body.IsStatic() ? BodyMotion::Static : BodyMotion::Dynamic;
    return !IsPassedByMovingBodies(body.GetObjectLayer())
        && CollisionOf(body.GetCollisionGroup()) != DefaultCollisionFilter(kind);
}
} // namespace

bool IsBehindOpening(const Plane& opening, const Vec3d& point)
{
    return opening.SignedDistanceTo(point) < -ApertureTolerance::CollisionCut;
}

bool IsMovingAtAnOpening(const JPH::Body& body1, const JPH::Body& body2)
{
    const JPH::ObjectLayer layer1 = body1.GetObjectLayer();
    const JPH::ObjectLayer layer2 = body2.GetObjectLayer();
    return IsMovingLayer(layer1) && IsMovingLayer(layer2)
        && (layer1 == PhysicsObjectLayers::MovingAtLocalCollision
            || layer2 == PhysicsObjectLayers::MovingAtLocalCollision);
}

BodyPairFilter::BodyPairFilter(PhysicsBodyId body)
    : Owner(body)
{
}

bool BodyPairFilter::CanCollide(const JPH::CollisionGroup& group, const JPH::CollisionGroup& other) const
{
    if (!FiltersMeet(CollisionOf(group), CollisionOf(other)))
        return false;
    const auto* filter = static_cast<const BodyPairFilter*>(other.GetGroupFilter());
    if (filter == nullptr)
        return !IsLocalSet; // a body at a set has a filter
    return (!IsLocalSet || MeetsLocalSet(Owner, filter->StaticCollision))
        && (!filter->IsLocalSet || MeetsLocalSet(filter->Owner, StaticCollision)) && !Excludes(filter->Owner);
}

bool BodyPairFilter::SaysNothing() const
{
    return Others.empty() && !StaticCollision.UsesLocalSet && !IsLocalSet && !HasOwnChannels;
}

bool BodyPairFilter::Excludes(PhysicsBodyId other) const
{
    return std::ranges::binary_search(Others, other.Value, {}, IdOf);
}

std::vector<BodyPairFilter::Exclusion>::iterator BodyPairFilter::Find(PhysicsBodyId other)
{
    return std::ranges::lower_bound(Others, other.Value, {}, IdOf);
}

bool BodyPairFilter::Exclude(PhysicsBodyId other, PairExclusion by)
{
    auto at = Find(other);
    const bool isNew = at == Others.end() || at->Other != other;
    if (isNew)
        at = Others.insert(at, Exclusion{ .Other = other });
    at->By |= static_cast<uint8_t>(by);
    return isNew;
}

bool BodyPairFilter::Include(PhysicsBodyId other, PairExclusion by)
{
    const auto at = Find(other);
    if (at == Others.end() || at->Other != other)
        return false;
    at->By &= static_cast<uint8_t>(~static_cast<uint8_t>(by));
    if (at->By != 0)
        return false;
    Others.erase(at);
    return true;
}

void BodyPairFilter::Forget(PhysicsBodyId other)
{
    std::erase_if(Others, [&](const Exclusion& held) { return held.Other == other; });
}

BodyPairFilters::BodyPairFilters(JPH::PhysicsSystem& system)
    : System(system)
{
}

BodyPairFilter* BodyPairFilters::FilterOf(PhysicsBodyId body) const
{
    const std::size_t index = ToJph(body).GetIndex();
    BodyPairFilter* filter = index < Filters.size() ? Filters[index].GetPtr() : nullptr;
    return filter != nullptr && filter->Body() == body ? filter : nullptr;
}

BodyPairFilter& BodyPairFilters::FilterFor(PhysicsBodyId body)
{
    if (BodyPairFilter* filter = FilterOf(body))
        return *filter;
    const std::size_t index = ToJph(body).GetIndex();
    if (index >= Filters.size())
        Filters.resize(index + 1);
    Filters[index] = new BodyPairFilter(body);
    Install(body, Filters[index]);
    return *Filters[index];
}

void BodyPairFilters::Install(PhysicsBodyId body, const BodyPairFilter* filter)
{
    const JPH::BodyLockWrite lock(System.GetBodyLockInterface(), ToJph(body));
    if (lock.Succeeded())
        lock.GetBody().GetCollisionGroup().SetGroupFilter(filter);
}

bool BodyPairFilters::Exclude(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by)
{
    const JPH::BodyInterface& bodies = System.GetBodyInterface();
    if (a == b || !bodies.IsAdded(ToJph(a)) || !bodies.IsAdded(ToJph(b)))
        return false;
    FilterFor(a).Exclude(b, by);
    return FilterFor(b).Exclude(a, by);
}

bool BodyPairFilters::Include(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by)
{
    if (!Excludes(a, b))
        return false;
    (void)FilterOf(a)->Include(b, by);
    if (!FilterOf(b)->Include(a, by))
        return false;
    DropIfSilent(a);
    DropIfSilent(b);
    return true;
}

bool BodyPairFilters::Excludes(PhysicsBodyId a, PhysicsBodyId b) const
{
    const BodyPairFilter* filter = FilterOf(a);
    return filter != nullptr && filter->Excludes(b);
}

bool BodyPairFilters::SetStaticCollision(PhysicsBodyId body, StaticCollisionSource source)
{
    JPH::BodyInterface& bodies = System.GetBodyInterface();
    if (!source.UsesLocalSet)
        source = {};
    if (!bodies.IsAdded(ToJph(body)) || !IsMovingLayer(bodies.GetObjectLayer(ToJph(body)))
        || StaticCollisionOf(body) == source)
        return false;
    FilterFor(body).StaticCollision = source;
    bodies.SetObjectLayer(ToJph(body), source.UsesLocalSet ? PhysicsObjectLayers::MovingAtLocalCollision
                                                           : PhysicsObjectLayers::Moving);
    DropIfSilent(body);
    return true;
}

StaticCollisionSource BodyPairFilters::StaticCollisionOf(PhysicsBodyId body) const
{
    const BodyPairFilter* filter = FilterOf(body);
    return filter != nullptr ? filter->StaticCollision : StaticCollisionSource{};
}

bool BodyPairFilters::SetChannels(PhysicsBodyId body, CollisionFilter channels)
{
    {
        const JPH::BodyLockWrite lock(System.GetBodyLockInterface(), ToJph(body));
        if (!lock.Succeeded() || CollisionOf(lock.GetBody().GetCollisionGroup()) == channels)
            return false;
        lock.GetBody().GetCollisionGroup().SetGroupID(channels.Is);
        lock.GetBody().GetCollisionGroup().SetSubGroupID(channels.Meets);
    }
    NoteChannels(body);
    return true;
}

void BodyPairFilters::NoteChannels(PhysicsBodyId body)
{
    if (HasChannelsToSay(*System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(body))))
    {
        FilterFor(body).HasOwnChannels = true;
    }
    else if (BodyPairFilter* const filter = FilterOf(body))
    {
        filter->HasOwnChannels = false;
        DropIfSilent(body);
    }
}

std::size_t BodyPairFilters::Count() const
{
    return static_cast<std::size_t>(
        std::ranges::count_if(Filters, [](const JPH::Ref<BodyPairFilter>& filter) { return filter != nullptr; }));
}

void BodyPairFilters::AddLocalSet(PhysicsBodyId body, const std::optional<Plane>& opening)
{
    BodyPairFilter& filter = FilterFor(body);
    filter.IsLocalSet = true;
    filter.Opening = opening;
}

bool BodyPairFilters::AreApartAt(PhysicsBodyId a, PhysicsBodyId b, const Vec3d& point) const
{
    const Plane* const ofA = OpeningReachedThrough(a, StaticCollisionOf(b));
    const Plane* const ofB = OpeningReachedThrough(b, StaticCollisionOf(a));
    return (ofA != nullptr && IsBehindOpening(*ofA, point)) || (ofB != nullptr && IsBehindOpening(*ofB, point));
}

const Plane* BodyPairFilters::OpeningReachedThrough(PhysicsBodyId body, StaticCollisionSource other) const
{
    const StaticCollisionSource named = StaticCollisionOf(body);
    if (!named.UsesLocalSet || named == other)
        return nullptr;
    const BodyPairFilter* set = FilterOf(named.LocalSet);
    return set != nullptr && set->Opening ? &*set->Opening : nullptr;
}

std::vector<PhysicsBodyId> BodyPairFilters::BodiesNaming(PhysicsBodyId set) const
{
    std::vector<PhysicsBodyId> naming;
    const BodyPairFilter* const filter = FilterOf(set);
    if (filter == nullptr || !filter->IsLocalSet)
        return naming;
    for (const JPH::Ref<BodyPairFilter>& other : Filters)
        if (other != nullptr && MeetsLocalSet(set, other->StaticCollision))
            naming.push_back(other->Body());
    return naming;
}

std::vector<PhysicsBodyId> BodyPairFilters::Forget(PhysicsBodyId body)
{
    const JPH::Ref<BodyPairFilter> filter = FilterOf(body);
    if (filter == nullptr)
        return {};
    const std::vector<PhysicsBodyId> naming = BodiesNaming(body);
    Filters[ToJph(body).GetIndex()] = nullptr;
    for (const BodyPairFilter::Exclusion& held : filter->Excluded())
    {
        FilterOf(held.Other)->Forget(body);
        DropIfSilent(held.Other);
    }
    for (const PhysicsBodyId other : naming)
        FilterOf(other)->StaticCollision.LocalSet = {};
    return naming;
}

// A body with no rule left goes back to having no filter, so it costs nothing again.
void BodyPairFilters::DropIfSilent(PhysicsBodyId body)
{
    if (!FilterOf(body)->SaysNothing())
        return;
    Install(body, nullptr);
    Filters[ToJph(body).GetIndex()] = nullptr;
}
