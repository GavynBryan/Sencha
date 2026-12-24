#include <gameplay_tags/EntityMatch.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagQuery.h>

#include <algorithm>

bool EntityHoldsTag(const World& world, EntityId entity, GameplayTagId tag, const GameplayTagRegistry& registry)
{
    const GameplayTagContainer* held = world.TryGetIfRegistered<GameplayTagContainer>(entity);
    return held != nullptr && held->HasDescendantOf(registry, tag);
}

bool EntityMatches(const World& world,
                   EntityId entity,
                   std::span<const ComponentId> components,
                   const GameplayTagQuery* tags,
                   const GameplayTagRegistry* registry)
{
    if (!world.IsAlive(entity))
        return false;
    if (std::ranges::any_of(components, [&](ComponentId component) { return !world.HasComponent(entity, component); }))
        return false;
    if (tags == nullptr)
        return true;
    static const GameplayTagContainer kNoTags{};
    const GameplayTagContainer* held = world.TryGetIfRegistered<GameplayTagContainer>(entity);
    return registry != nullptr && tags->Matches(held != nullptr ? *held : kNoTags, *registry);
}
