#include <authored/HeldLeases.h>

#include <ecs/World.h>

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace
{
auto KeyOf(const HeldLease& held)
{
    return std::tuple(held.Owner.Entity, held.Owner.Key, held.Lease.Value);
}
} // namespace

void HeldLeases::Take(HeldLease held)
{
    held.Taken = ++LastTaken;
    const auto at = std::ranges::lower_bound(Held, KeyOf(held), {}, KeyOf);
    if (at != Held.end() && KeyOf(*at) == KeyOf(held))
    {
        held.Order = at->Order;
        *at = std::move(held);
        return;
    }
    held.Order = ++LastOrder;
    Held.insert(at, std::move(held));
}

const HeldLease* HeldLeases::Find(VerbId lease, const LeaseOwner& owner) const
{
    const auto key = KeyOf(HeldLease{ .Lease = lease, .Owner = owner });
    const auto at = std::ranges::lower_bound(Held, key, {}, KeyOf);
    return at != Held.end() && KeyOf(*at) == key ? &*at : nullptr;
}

std::span<const HeldLease> HeldLeases::Under(const LeaseKeys& keys) const
{
    const auto byKey = [](const HeldLease& held) { return std::pair(held.Owner.Entity, held.Owner.Key); };
    const auto first = std::ranges::lower_bound(Held, std::pair(keys.Entity(), keys.First()), {}, byKey);
    const auto last = std::ranges::upper_bound(Held, std::pair(keys.Entity(), keys.Last()), {}, byKey);
    return { first, last };
}

void HeldLeases::LetGo(VerbId lease, const LeaseOwner& owner)
{
    if (const HeldLease* held = Find(lease, owner))
        Held.erase(Held.begin() + (held - Held.data()));
}

void HeldLeases::CollectAbandoned(const World& world, std::vector<HeldLease>& out) const
{
    std::ranges::copy_if(Held, std::back_inserter(out),
                         [&](const HeldLease& held) { return !world.IsAlive(held.Owner.Entity); });
}
