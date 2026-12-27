#include <logic/Claims.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <cmath>

bool ClaimBoard::CanTake(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder,
                         std::uint32_t capacity) const
{
    if (!holder.IsSet() || !group.IsValid() || !claim.IsValid())
        return false;
    return std::ranges::find(Places, Place{ group, claim, holder }) != Places.end() || Count(group, claim) < capacity;
}

bool ClaimBoard::Take(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder, std::uint32_t capacity)
{
    if (!CanTake(group, claim, holder, capacity))
        return false;
    const Place place{ group, claim, holder };
    if (std::ranges::find(Places, place) == Places.end())
        Places.push_back(place);
    return true;
}

bool ClaimBoard::MoveTo(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder, std::uint32_t capacity)
{
    if (!Take(group, claim, holder, capacity))
        return false;
    const Place taken{ group, claim, holder };
    std::erase_if(Places, [&](const Place& place) { return place.Holder == holder && place != taken; });
    return true;
}

void ClaimBoard::Release(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder)
{
    std::erase_if(Places, [&](const Place& place) {
        return place.Group == group && place.Claim == claim && place.Holder == holder;
    });
}

void ClaimBoard::ReleaseAll(const LeaseOwner& holder)
{
    std::erase_if(Places, [&](const Place& place) { return place.Holder == holder; });
}

std::uint32_t ClaimBoard::Count(GameplayTagId group, GameplayTagId claim) const
{
    return static_cast<std::uint32_t>(std::ranges::count_if(Places, [&](const Place& place) {
        return place.Group == group && place.Claim == claim;
    }));
}

bool ClaimBoard::Holds(GameplayTagId group, GameplayTagId claim, EntityId entity) const
{
    return std::ranges::any_of(Places, [&](const Place& place) {
        return place.Group == group && place.Claim == claim && place.Holder.Entity == entity;
    });
}

std::uint32_t CountGroupMembers(const World& world, GameplayTagId group, const GameplayTagRegistry& tags)
{
    if (!group.IsValid() || !world.IsRegistered<GameplayTagContainer>())
        return 0;
    std::uint32_t members = 0;
    world.ForEachComponent<GameplayTagContainer>([&](EntityId, const GameplayTagContainer& held) {
        if (held.HasDescendantOf(tags, group))
            ++members;
    });
    return members;
}

std::uint32_t ClaimCapacity(std::uint32_t count, float share, std::uint32_t members)
{
    const float shared = std::isfinite(share) && share > 0.0f ? std::floor(share * static_cast<float>(members)) : 0.0f;
    return std::max(count, static_cast<std::uint32_t>(shared));
}
