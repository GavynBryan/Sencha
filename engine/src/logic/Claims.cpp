#include <logic/Claims.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>

void ClaimBoard::Prune(const World& world)
{
    std::erase_if(Places, [&](const Place& place) { return !world.IsAlive(place.Holder.Entity); });
}

bool ClaimBoard::Take(const World& world, GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder,
                      std::uint32_t capacity)
{
    if (!holder.IsSet() || !group.IsValid() || !claim.IsValid())
        return false;
    Prune(world);
    std::uint32_t held = 0;
    for (const Place& place : Places)
    {
        if (place.Group != group || place.Claim != claim)
            continue;
        if (place.Holder == holder)
            return true;
        ++held;
    }
    if (held >= capacity)
        return false;
    Places.push_back({ group, claim, holder });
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

std::uint32_t ClaimBoard::Count(const World& world, GameplayTagId group, GameplayTagId claim) const
{
    return static_cast<std::uint32_t>(std::ranges::count_if(Places, [&](const Place& place) {
        return place.Group == group && place.Claim == claim && world.IsAlive(place.Holder.Entity);
    }));
}

bool ClaimBoard::Holds(const World& world, GameplayTagId group, GameplayTagId claim, EntityId entity) const
{
    return world.IsAlive(entity) && std::ranges::any_of(Places, [&](const Place& place) {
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

void CollectGroupMembers(const World& world, GameplayTagId group, const GameplayTagRegistry& tags,
                         std::vector<EntityId>& out)
{
    out.clear();
    if (!group.IsValid() || !world.IsRegistered<GameplayTagContainer>())
        return;
    world.ForEachComponent<GameplayTagContainer>([&](EntityId member, const GameplayTagContainer& held) {
        if (held.HasDescendantOf(tags, group))
            out.push_back(member);
    });
    std::ranges::sort(out);
}

namespace
{
    [[nodiscard]] bool StandsWithin(const World& world, EntityId member, const Vec3d& centre, float radius)
    {
        const WorldTransform* pose = world.TryGet<WorldTransform>(member);
        return pose != nullptr && (pose->Value.Position - centre).Magnitude() <= radius;
    }
}

void CollectGroupMembersWithin(const World& world, GameplayTagId group, const GameplayTagRegistry& tags,
                               const Vec3d& centre, float radius, std::vector<EntityId>& out)
{
    CollectGroupMembers(world, group, tags, out);
    if (!world.IsRegistered<WorldTransform>())
        out.clear();
    std::erase_if(out, [&](EntityId member) { return !StandsWithin(world, member, centre, radius); });
}

void CollectGroupMembersWithin(const World& world, std::span<const EntityId> members, const Vec3d& centre,
                               float radius, std::vector<EntityId>& out)
{
    out.clear();
    if (!world.IsRegistered<WorldTransform>())
        return;
    for (const EntityId member : members)
        if (StandsWithin(world, member, centre, radius))
            out.push_back(member);
}

std::span<const EntityId> GroupRoster::Members(const World& world, GameplayTagId group, const GameplayTagRegistry& tags)
{
    for (std::size_t index = 0; index < Used; ++index)
        if (Entries[index].Group == group)
            return Entries[index].Members;
    if (Used == Entries.size())
        Entries.emplace_back();
    Entry& entry = Entries[Used++];
    entry.Group = group;
    CollectGroupMembers(world, group, tags, entry.Members);
    if (Partitions != nullptr)
        std::erase_if(entry.Members,
                      [&](EntityId member) { return !Partitions->Contains(world.GetEntityPartition(member)); });
    ++WalkCount;
    return entry.Members;
}

std::uint32_t ClaimCapacity(std::uint32_t count, float share, std::uint32_t members)
{
    const float shared = std::isfinite(share) && share > 0.0f ? std::floor(share * static_cast<float>(members)) : 0.0f;
    return std::max(count, static_cast<std::uint32_t>(shared));
}
