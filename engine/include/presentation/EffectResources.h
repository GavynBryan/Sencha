#pragma once

#include <authored/VerbInvocation.h>
#include <ecs/World.h>
#include <presentation/EffectTiming.h>
#include <time/SimClock.h>

// For a World resource that keeps presented effects, where the World has one.

template <typename Effects>
void PresentEffects(World& world, const PresentationClock& now)
{
    if (Effects* effects = world.TryGetResource<Effects>())
        effects->Update(world, now);
}

// Lets go of what the invocation's owner holds.
template <typename Effects>
void EndHeldEffects(World& world, const VerbInvocation& invocation, const FixedSimulationLoop& clock)
{
    if (Effects* effects = world.TryGetResource<Effects>())
        effects->Release(invocation.Owner, EffectTickOf(invocation, clock), clock.GetFixedDt());
}
