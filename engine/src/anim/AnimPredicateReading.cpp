#include <anim/AnimPredicateReading.h>

#include <anim/AnimFacts.h>
#include <anim/AnimRequestSet.h>
#include <anim/AnimRigBinding.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>

std::span<const std::uint32_t> AnimFactsOf(const World& world, EntityId entity, const AnimBoundRig& rig)
{
    if (const AnimFacts* small = world.TryGetIfRegistered<AnimFacts>(entity))
        return { small->Values, std::min(rig.Slots.size(), kAnimFactsSmall) };
    if (const AnimFactsLarge* large = world.TryGetIfRegistered<AnimFactsLarge>(entity))
        return { large->Values, std::min(rig.Slots.size(), kAnimFactsLarge) };
    return {};
}

AnimPredicateInputs AnimPredicateInputsOf(const World& world, EntityId entity, std::span<const std::uint32_t> facts,
                                          AnimTick now, double tickSeconds)
{
    return { .Facts = facts,
             .Tags = world.TryGetIfRegistered<GameplayTagContainer>(entity),
             .Registry = world.TryGetResource<GameplayTagRegistry>(),
             .Requests = world.TryGetIfRegistered<AnimRequestSet>(entity),
             .Now = now,
             .TickSeconds = tickSeconds };
}
