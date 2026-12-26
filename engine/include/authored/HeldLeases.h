#pragma once

#include <authored/AuthoredValue.h>
#include <authored/LeaseKeys.h>
#include <authored/VerbId.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

class World;

struct HeldLease
{
    VerbId Lease;
    LeaseOwner Owner;
    // What it is held on, where its verb names a target.
    EntityId Target{};
    // Counts up with each hold taken, so a later one is greater.
    std::uint64_t Order = 0;
    // What it was taken with, for a cosmetic one that other machines are to show too.
    std::shared_ptr<const AuthoredArguments> ToRelay{};
    // Counts up each time it is taken, taken again included.
    std::uint64_t Taken = 0;
};

// Every hold taken through a verb and not yet let go, sorted by holder.
class HeldLeases
{
public:
    // Taken again by the same holder, it is the same hold, in its first place.
    void Take(HeldLease held);
    void LetGo(VerbId lease, const LeaseOwner& owner);

    [[nodiscard]] const HeldLease* Find(VerbId lease, const LeaseOwner& owner) const;
    // By holder and key. Valid until a hold is taken or let go.
    [[nodiscard]] std::span<const HeldLease> Under(const LeaseKeys& keys) const;
    // Appends the holds whose holder has ended, in the order they are kept.
    void CollectAbandoned(const World& world, std::vector<HeldLease>& out) const;
    // The same.
    [[nodiscard]] std::span<const HeldLease> All() const { return Held; }
    [[nodiscard]] std::size_t Count() const { return Held.size(); }

private:
    std::vector<HeldLease> Held;
    std::uint64_t LastOrder = 0;
    std::uint64_t LastTaken = 0;
};
