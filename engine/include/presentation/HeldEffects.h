#pragma once

#include <presentation/EffectTiming.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <ecs/World.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// For presented effects that each keep their EffectTiming as `Timing`.

template <typename Effect>
void ReleaseHeldEffects(std::vector<Effect>& effects, const LeaseOwner& holder, std::uint64_t tick,
                        double tickSeconds)
{
    for (Effect& effect : effects)
        if (effect.Timing.Holder.IsSet() && effect.Timing.Holder == holder)
            effect.Timing.ReleaseAfter(tick, tickSeconds);
}

// For effects that name their Entity and keep their LastHolder once let go, so that one taken up again goes on from
// what it shows. What `holder` holds on any other entity is let go.
template <typename Effect>
Effect& TakeUpHold(std::vector<Effect>& effects, EntityId entity, const LeaseOwner& holder, std::uint64_t tick,
                   double tickSeconds)
{
    ReleaseHeldEffects(effects, holder, tick, tickSeconds);
    const auto held = std::ranges::find_if(
        effects, [&](const Effect& before) { return before.LastHolder == holder && before.Entity == entity; });
    if (held != effects.end())
        return *held;
    return effects.emplace_back(Effect{ .Entity = entity, .LastHolder = holder });
}

// For one held or not. What the same holder held before is let go as this one starts. Past `capacity` the one
// least by `worth` gives way, and the rest keep their order.
template <typename Effect, typename Worth>
void StartEffectWithin(std::vector<Effect>& effects, std::size_t capacity, Effect effect, double tickSeconds,
                       Worth worth)
{
    ReleaseHeldEffects(effects, effect.Timing.Holder, effect.Timing.StartTick, tickSeconds);
    if (effects.size() >= capacity)
        effects.erase(std::ranges::min_element(effects, {}, worth));
    effects.push_back(std::move(effect));
}

template <typename Effect>
void DropEffectsOfDeadEntities(std::vector<Effect>& effects, const World& world)
{
    std::erase_if(effects, [&](const Effect& effect) { return !world.IsAlive(effect.Entity); });
}

template <typename Effect>
void DropExpiredEffects(std::vector<Effect>& effects, const PresentationClock& now)
{
    std::erase_if(effects, [&](const Effect& effect) { return effect.Timing.Expired(effect.Timing.Elapsed(now)); });
}
