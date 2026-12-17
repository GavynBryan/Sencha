#include "BodyPairExclusions.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>

BodyPairFilter::BodyPairFilter(PhysicsBodyId body)
    : Owner(body)
{
}

bool BodyPairFilter::CanCollide(const JPH::CollisionGroup&, const JPH::CollisionGroup& other) const
{
    const auto* filter = static_cast<const BodyPairFilter*>(other.GetGroupFilter());
    return filter == nullptr || !Excludes(filter->Body());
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

BodyPairExclusions::BodyPairExclusions(const JPH::PhysicsSystem& system)
    : System(system)
{
}

BodyPairFilter* BodyPairExclusions::FilterOf(PhysicsBodyId body) const
{
    const std::size_t index = ToJph(body).GetIndex();
    BodyPairFilter* filter = index < Filters.size() ? Filters[index].GetPtr() : nullptr;
    return filter != nullptr && filter->Body() == body ? filter : nullptr;
}

BodyPairFilter& BodyPairExclusions::FilterFor(PhysicsBodyId body)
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

void BodyPairExclusions::Install(PhysicsBodyId body, const BodyPairFilter* filter)
{
    const JPH::BodyLockWrite lock(System.GetBodyLockInterface(), ToJph(body));
    if (lock.Succeeded())
        lock.GetBody().GetCollisionGroup().SetGroupFilter(filter);
}

bool BodyPairExclusions::Exclude(PhysicsBodyId a, PhysicsBodyId b)
{
    const JPH::BodyInterface& bodies = System.GetBodyInterface();
    if (a == b || !bodies.IsAdded(ToJph(a)) || !bodies.IsAdded(ToJph(b)) || Excludes(a, b))
        return false;
    FilterFor(a).Exclude(b);
    FilterFor(b).Exclude(a);
    return true;
}

bool BodyPairExclusions::Include(PhysicsBodyId a, PhysicsBodyId b)
{
    if (!Excludes(a, b))
        return false;
    RemoveFrom(a, b);
    RemoveFrom(b, a);
    return true;
}

bool BodyPairExclusions::Excludes(PhysicsBodyId a, PhysicsBodyId b) const
{
    const BodyPairFilter* filter = FilterOf(a);
    return filter != nullptr && filter->Excludes(b);
}

void BodyPairExclusions::Forget(PhysicsBodyId body)
{
    const JPH::Ref<BodyPairFilter> filter = FilterOf(body);
    if (filter == nullptr)
        return;
    for (const PhysicsBodyId other : filter->Excluded())
        RemoveFrom(other, body);
    Filters[ToJph(body).GetIndex()] = nullptr;
}

// A body with no pair left goes back to having no filter, so it costs nothing again.
void BodyPairExclusions::RemoveFrom(PhysicsBodyId body, PhysicsBodyId other)
{
    BodyPairFilter* filter = FilterOf(body);
    filter->Include(other);
    if (!filter->Excluded().empty())
        return;
    Install(body, nullptr);
    Filters[ToJph(body).GetIndex()] = nullptr;
}
