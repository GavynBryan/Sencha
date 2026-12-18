#include "BodyPairFilters.h"

#include "PhysicsWorldImpl.h"
#include "StaticCollisionFilter.h"

#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>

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
    return std::ranges::binary_search(Others, other.Value, {}, &PhysicsBodyId::Value);
}

void BodyPairFilter::Exclude(PhysicsBodyId other)
{
    Others.insert(std::ranges::lower_bound(Others, other.Value, {}, &PhysicsBodyId::Value), other);
}

void BodyPairFilter::Include(PhysicsBodyId other)
{
    std::erase(Others, other);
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

bool BodyPairFilters::Exclude(PhysicsBodyId a, PhysicsBodyId b)
{
    const JPH::BodyInterface& bodies = System.GetBodyInterface();
    if (a == b || !bodies.IsAdded(ToJph(a)) || !bodies.IsAdded(ToJph(b)) || Excludes(a, b))
        return false;
    FilterFor(a).Exclude(b);
    FilterFor(b).Exclude(a);
    return true;
}

bool BodyPairFilters::Include(PhysicsBodyId a, PhysicsBodyId b)
{
    if (!Excludes(a, b))
        return false;
    RemoveFrom(a, b);
    RemoveFrom(b, a);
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

void BodyPairFilters::NoteChannels(PhysicsBodyId body, CollisionFilter channels, CollisionFilter kindDefault)
{
    if (body.IsValid() && channels != kindDefault)
        FilterFor(body).HasOwnChannels = true;
}

void BodyPairFilters::AddLocalSet(PhysicsBodyId body)
{
    FilterFor(body).IsLocalSet = true;
}

std::vector<PhysicsBodyId> BodyPairFilters::Forget(PhysicsBodyId body)
{
    std::vector<PhysicsBodyId> named;
    const JPH::Ref<BodyPairFilter> filter = FilterOf(body);
    if (filter == nullptr)
        return named;
    Filters[ToJph(body).GetIndex()] = nullptr;
    for (const PhysicsBodyId other : filter->Excluded())
        RemoveFrom(other, body);
    if (!filter->IsLocalSet)
        return named;
    for (const JPH::Ref<BodyPairFilter>& other : Filters)
        if (other != nullptr && MeetsLocalSet(body, other->StaticCollision))
        {
            other->StaticCollision.LocalSet = {};
            named.push_back(other->Body());
        }
    return named;
}

void BodyPairFilters::RemoveFrom(PhysicsBodyId body, PhysicsBodyId other)
{
    FilterOf(body)->Include(other);
    DropIfSilent(body);
}

// A body with no rule left goes back to having no filter, so it costs nothing again.
void BodyPairFilters::DropIfSilent(PhysicsBodyId body)
{
    if (!FilterOf(body)->SaysNothing())
        return;
    Install(body, nullptr);
    Filters[ToJph(body).GetIndex()] = nullptr;
}
