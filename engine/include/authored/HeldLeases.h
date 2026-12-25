#pragma once

#include <authored/VerbId.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>

#include <vector>

class World;

struct HeldLease
{
    VerbId Lease;
    LeaseOwner Owner;
    // What it is held on, where its verb names a target.
    EntityId Target;
};

// Every hold taken through a verb and not yet let go, sorted by holder.
class HeldLeases
{
public:
    // Taken again by the same holder, it is the same hold.
    void Take(const HeldLease& held);
    void LetGo(VerbId lease, const LeaseOwner& owner);

    [[nodiscard]] const HeldLease* Find(VerbId lease, const LeaseOwner& owner) const;
    // Appends the holds whose holder has ended, in the order they are kept.
    void CollectAbandoned(const World& world, std::vector<HeldLease>& out) const;
    [[nodiscard]] std::size_t Count() const { return Held.size(); }

private:
    std::vector<HeldLease> Held;
};
