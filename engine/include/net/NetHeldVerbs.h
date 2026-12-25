#pragma once

#include <authored/PresentedHolds.h>
#include <authored/VerbRegistry.h>
#include <ecs/EntityId.h>
#include <net/NetAuthoredValue.h>
#include <net/NetLastingFacts.h>

#include <cstdint>
#include <span>

class VerbDispatcher;
class World;
struct HeldLease;

// Authority: names, within a pass of `facts`, each hold its own content has taken for the other machines to show.
void NetNameHeldVerbs(std::span<const HeldLease> held, const VerbRegistry& verbs, const NetWireNames& names,
                      const NetZoneOfEntity& zoneOf, NetFactPublisher& facts);

// Every other machine: holds here what the authority's content holds there.
class NetHeldVerbPresenter
{
public:
    // Once a frame. What is on an entity that is not here is taken once it is.
    void Present(World& world, VerbDispatcher& verbs, const NetWireNames& names, const NetFactStore& facts,
                 std::uint64_t tick);

    [[nodiscard]] std::size_t Count() const { return Holds.Count(); }

private:
    void TakeAsTold(const NetFactStore::Fact& fact, VerbDispatcher& verbs, const NetWireNames& names,
                    const PresentedHoldName& name, std::uint64_t tick);

    // Holds them here, whoever holds them there: that may be something this machine is never told of.
    EntityId Holder;
    // The newest fact that was looked at.
    std::uint64_t LastTold = 0;
    PresentedHolds Holds{ "held on the authority" };
};

// What a session keeps of lasting facts: the authority publishes, and every other machine is told.
struct NetLastingFactState
{
    NetFactPublisher Publishing;
    NetFactStore Told;
    NetHeldVerbPresenter HeldVerbs;
};
