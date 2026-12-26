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

template <typename Effect>
void DropExpiredEffects(std::vector<Effect>& effects, const PresentationClock& now)
{
    std::erase_if(effects, [&](const Effect& effect) { return effect.Timing.Expired(effect.Timing.Elapsed(now)); });
}

// Lets go of all that `holder` holds, and gives back its effect on `entity`, or a new one. The caller reads what that
// still shows, to go on from there, and then gives it a Timing. For effects that keep an Entity and a LastHolder.
template <typename Effect>
Effect& TakeUpHold(std::vector<Effect>& effects, EntityId entity, const LeaseOwner& holder, std::uint64_t tick,
                   double tickSeconds)
{
    // Several ticks may run before a frame drops what ended in them.
    DropExpiredEffects(effects, { .Tick = tick, .Alpha = 0.0, .TickSeconds = tickSeconds });
    ReleaseHeldEffects(effects, holder, tick, tickSeconds);
    const auto held = std::ranges::find_if(
        effects, [&](const Effect& before) { return before.LastHolder == holder && before.Entity == entity; });
    if (held != effects.end())
        return *held;
    return effects.emplace_back(Effect{ .Entity = entity, .LastHolder = holder });
}

// For an effect that is held or that ends by itself. What the same holder held before is let go as this one starts.
// Past `capacity` the one least by `worth` gives way, and the rest keep their order.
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
