#pragma once

#include <camera/CameraEffectTiming.h>
#include <ecs/LeaseOwner.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// For presented effects that each keep their CameraEffectTiming as `Timing`.

template <typename Effect>
void ReleaseHeldEffects(std::vector<Effect>& effects, const LeaseOwner& holder, std::uint64_t tick,
                        double tickSeconds)
{
    for (Effect& effect : effects)
        if (effect.Timing.Holder.IsSet() && effect.Timing.Holder == holder)
            effect.Timing.ReleaseAfter(tick, tickSeconds);
}

// What the same holder held before is let go as this one starts. Past `capacity` the weakest by `strength`
// gives way to it.
template <typename Effect, typename Strength>
void StartHeldEffect(std::vector<Effect>& effects, std::size_t capacity, Effect effect, double tickSeconds,
                     Strength strength)
{
    ReleaseHeldEffects(effects, effect.Timing.Holder, effect.Timing.StartTick, tickSeconds);
    if (effects.size() < capacity)
    {
        effects.push_back(std::move(effect));
        return;
    }
    *std::ranges::min_element(effects, {}, strength) = std::move(effect);
}

template <typename Effect>
void DropExpiredEffects(std::vector<Effect>& effects, const CameraEffectClock& now)
{
    std::erase_if(effects, [&](const Effect& effect) { return effect.Timing.Expired(effect.Timing.Elapsed(now)); });
}
