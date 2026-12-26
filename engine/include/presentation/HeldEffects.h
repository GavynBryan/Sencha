#pragma once

#include <presentation/EffectTiming.h>
#include <ecs/LeaseOwner.h>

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
void DropExpiredEffects(std::vector<Effect>& effects, const PresentationClock& now)
{
    std::erase_if(effects, [&](const Effect& effect) { return effect.Timing.Expired(effect.Timing.Elapsed(now)); });
}
