#pragma once

#include "AbilityActor.h"
#include "AbilityPass.h"

#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityPressBuffer.h>

#include <cstddef>
#include <cstdint>
#include <vector>

class GameplayTagRegistry;

// A grant bound to the pressed action. A copy: a start may revoke or add grants, or intern a grant entry, moving both
// the grant and its binding.
struct AbilityPressListener
{
    AbilityGrant Grant;
    std::int32_t Priority = 0;
    AbilityConsume Consume = AbilityConsume::Exclusive;
    AbilityWhenBlocked WhenBlocked = AbilityWhenBlocked::Consume;
    std::uint16_t BufferTicks = 0;
};

// One actor's presses and releases, brought to the abilities bound to them
// (docs/gameplay/abilitykit.md, "Grants and input").
class AbilityPresses
{
public:
    // `listeners` is the caller's to reuse, so a warm pass allocates nothing.
    AbilityPresses(AbilityPass& pass, const AbilityActor& actor, const AbilityGrantEntries& entries,
                   const GameplayTagRegistry* tags, std::vector<AbilityPressListener>& listeners);

    // The presses that waited, then the tick's own edges, in the order they happened.
    void Bring();

private:
    void OfferWaiting();
    void Press(std::uint8_t action, std::uint8_t edge);
    void Release(std::uint8_t action, bool interrupted);
    // What the release means to what runs in `slot`, if the action started it.
    void ReleaseSlot(std::size_t slot, std::uint8_t action, bool interrupted);

    [[nodiscard]] bool EndToggles(std::uint8_t action);
    // The grants bound to `action` whose context holds, highest priority first, then in grant order.
    void FindListeners(std::uint8_t action);
    // Offers the press to the exclusive listeners. True when none took it and one will still hear it next tick.
    [[nodiscard]] bool OfferToExclusives(const AbilityPress& press);
    void OfferToObservers(const AbilityPress& press);
    AbilityStart Start(const AbilityPressListener& listener, const AbilityPress& press);
    [[nodiscard]] bool SharesItsPriority(std::size_t exclusive) const;

    [[nodiscard]] AbilityPressBuffer* Buffer() const;
    void KeepWaiting(const AbilityPress& press);
    // A press that waits is traced on its own tick, not again each time it is offered.
    void TraceUnlessWaiting(const AbilityPress& press, const AbilityTraceRecord& record);
    [[nodiscard]] const AbilityEffectiveBinding* BindingOf(const AbilityRecord& record) const;

    AbilityPass& Pass;
    const AbilityActor& Actor;
    const AbilityGrantEntries& Entries;
    const GameplayTagRegistry* Tags;
    std::vector<AbilityPressListener>& Listeners;
};
