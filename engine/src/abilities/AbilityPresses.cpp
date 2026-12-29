#include "AbilityPresses.h"

#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <functional>

AbilityPresses::AbilityPresses(AbilityPass& pass, const AbilityActor& actor, const AbilityGrantEntries& entries,
                               const GameplayTagRegistry* tags, std::vector<AbilityPressListener>& listeners)
    : Pass(pass)
    , Actor(actor)
    , Entries(entries)
    , Tags(tags)
    , Listeners(listeners)
{
}

void AbilityPresses::Bring()
{
    OfferWaiting();
    const std::span<const InputActionEdge> edges = Actor.Input.Edges;
    for (std::size_t e = 0; e < edges.size() && Actor.Alive(); ++e)
    {
        const InputActionEdge edge = edges[e];
        if (edge.Kind == InputEdgeKind::Press)
            Press(edge.Action, static_cast<std::uint8_t>(e));
        else
            Release(edge.Action, edge.Kind == InputEdgeKind::InterruptedRelease);
    }
}

void AbilityPresses::OfferWaiting()
{
    const World& reader = *Actor.Entities;
    const AbilityPressBuffer* const buffer = reader.TryGet<AbilityPressBuffer>(Actor.Entity);
    if (buffer == nullptr || buffer->Count == 0)
        return;
    const AbilityPressBuffer waited = *buffer;
    Buffer()->Count = 0;
    for (const AbilityPress& press : waited.Waiting())
    {
        if (!Actor.Alive())
            return;
        // A client's command clock may be set back past the press.
        if (press.Source != Actor.Source || press.Tick > Pass.Tick())
            continue;
        FindListeners(press.Action);
        if (OfferToExclusives(press))
            KeepWaiting(press);
    }
}

void AbilityPresses::Press(std::uint8_t action, std::uint8_t edge)
{
    if (AbilityPressBuffer* const buffer = Buffer())
        buffer->Forget(action);
    if (EndToggles(action))
        return;
    const AbilityPress press{ .Tick = Pass.Tick(), .Source = Actor.Source, .Action = action, .Edge = edge };
    FindListeners(action);
    if (OfferToExclusives(press))
        KeepWaiting(press);
    OfferToObservers(press);
}

void AbilityPresses::Release(std::uint8_t action, bool interrupted)
{
    if (AbilityPressBuffer* const buffer = Buffer())
    {
        if (interrupted)
            buffer->Forget(action);
        else if (AbilityPress* const press = buffer->Find(action))
            press->Released = true;
    }
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        ReleaseSlot(slot, action, interrupted);
}

void AbilityPresses::ReleaseSlot(std::size_t slot, std::uint8_t action, bool interrupted)
{
    if (!Pass.Runs(Actor, slot) || Actor.Record(slot).TriggerAction != action)
        return;
    AbilityRecord& record = Actor.Record(slot);
    const AbilityEffectiveBinding* binding = BindingOf(record);
    if (binding == nullptr || binding->Policy == AbilityInputPolicy::Press)
        return;
    if (interrupted && binding->OnInterrupt == AbilityInterrupt::Cancel)
        return Pass.End(Actor, slot, AbilityEndReason::InputInterrupted);
    // A toggle ends on its next press; its release is the key coming up.
    if (binding->Policy == AbilityInputPolicy::Toggle && !interrupted)
        return;
    record.Released = true;
    Pass.Run(Actor, slot);
}

bool AbilityPresses::EndToggles(std::uint8_t action)
{
    bool ended = false;
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
    {
        if (!Pass.Runs(Actor, slot) || Actor.Record(slot).TriggerAction != action)
            continue;
        AbilityRecord& record = Actor.Record(slot);
        const AbilityEffectiveBinding* binding = BindingOf(record);
        if (binding == nullptr || binding->Policy != AbilityInputPolicy::Toggle)
            continue;
        record.Released = true;
        Pass.Run(Actor, slot);
        ended = true;
    }
    return ended;
}

void AbilityPresses::FindListeners(std::uint8_t action)
{
    static const GameplayTagContainer kNoTags{};
    const GameplayTagContainer* const held = Actor.Tags();
    Listeners.clear();
    for (const AbilityGrant& grant : Actor.Grants())
    {
        const AbilityEffectiveBinding* const bound = Entries.Binding(grant.Entry);
        if (bound == nullptr || bound->Action != action)
            continue;
        if (bound->HasContext
            && (Tags == nullptr || !bound->Context.Matches(held != nullptr ? *held : kNoTags, *Tags)))
            continue;
        const auto after =
            std::ranges::upper_bound(Listeners, bound->Priority, std::greater{}, &AbilityPressListener::Priority);
        Listeners.insert(after, { .Grant = grant, .Priority = bound->Priority, .Consume = bound->Consume,
                                  .WhenBlocked = bound->WhenBlocked, .BufferTicks = bound->BufferTicks });
    }
}

bool AbilityPresses::OfferToExclusives(const AbilityPress& press)
{
    const std::uint64_t age = Pass.Tick() - press.Tick;
    bool heardNextTick = false;
    for (std::size_t i = 0; i < Listeners.size(); ++i)
    {
        const AbilityPressListener& listener = Listeners[i];
        if (listener.Consume != AbilityConsume::Exclusive)
            continue;
        const AbilityActivationKey key{ .CommandTick = press.Tick, .Ability = listener.Grant.Ability, .Origin = press.Edge };
        if (SharesItsPriority(i))
        {
            TraceUnlessWaiting(press, { .Actor = Actor.Entity, .Key = key, .Event = AbilityTraceEvent::BindingAmbiguous });
            return heardNextTick;
        }
        if (age <= listener.BufferTicks)
        {
            const AbilityStart start = Start(listener, press);
            if (start.Started())
            {
                if (press.Released)
                    ReleaseSlot(static_cast<std::size_t>(start.Slot), press.Action, false);
                return false;
            }
            // Left to the authority when there is no refusal.
            heardNextTick |= start.Refusal != AbilityRefusal::None && age < listener.BufferTicks;
        }
        if (listener.WhenBlocked == AbilityWhenBlocked::Consume)
        {
            TraceUnlessWaiting(press, { .Actor = Actor.Entity, .Key = key, .Event = AbilityTraceEvent::Blocked });
            return heardNextTick;
        }
    }
    return heardNextTick;
}

void AbilityPresses::OfferToObservers(const AbilityPress& press)
{
    for (const AbilityPressListener& listener : Listeners)
        if (listener.Consume == AbilityConsume::Observe && Actor.Alive())
            (void)Start(listener, press);
}

AbilityStart AbilityPresses::Start(const AbilityPressListener& listener, const AbilityPress& press)
{
    const AbilityActivationKey key{ .CommandTick = press.Tick, .Ability = listener.Grant.Ability, .Origin = press.Edge };
    return Pass.TryStart(Actor, listener.Grant, key, press.Action, EntityId{});
}

bool AbilityPresses::SharesItsPriority(std::size_t exclusive) const
{
    const auto next = std::find_if(Listeners.begin() + static_cast<std::ptrdiff_t>(exclusive) + 1, Listeners.end(),
                                   [](const AbilityPressListener& listener) {
                                       return listener.Consume == AbilityConsume::Exclusive;
                                   });
    return next != Listeners.end() && next->Priority == Listeners[exclusive].Priority;
}

AbilityPressBuffer* AbilityPresses::Buffer() const
{
    return Actor.Alive() ? Actor.Entities->TryGet<AbilityPressBuffer>(Actor.Entity) : nullptr;
}

void AbilityPresses::KeepWaiting(const AbilityPress& press)
{
    if (!Actor.Alive())
        return;
    AbilityPressBuffer* buffer = Buffer();
    if (buffer == nullptr)
    {
        Actor.Entities->AddComponent<AbilityPressBuffer>(Actor.Entity, {});
        buffer = Buffer();
    }
    if (const std::optional<AbilityPress> forgotten = buffer->Keep(press))
        Pass.Trace({ .Actor = Actor.Entity,
                     .Key = { .CommandTick = forgotten->Tick, .Ability = {}, .Origin = forgotten->Edge },
                     .Event = AbilityTraceEvent::PressForgotten });
}

void AbilityPresses::TraceUnlessWaiting(const AbilityPress& press, const AbilityTraceRecord& record)
{
    if (press.Tick == Pass.Tick())
        Pass.Trace(record);
}

const AbilityEffectiveBinding* AbilityPresses::BindingOf(const AbilityRecord& record) const
{
    const AbilityGrant* const grant = Actor.Grant(record.Grant);
    return grant != nullptr ? Entries.Binding(grant->Entry) : nullptr;
}
