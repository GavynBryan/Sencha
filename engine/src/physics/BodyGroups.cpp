#include "BodyGroups.h"

#include <algorithm>

namespace
{
constexpr auto kByLeader = [](const auto& group) { return group.Leader.Value; };
} // namespace

void BodyGroups::Add(const BodyGroup& group)
{
    for (const PhysicsBodyId body : group.Bodies())
        Leaders.emplace(body, group.Leader);
    Groups.insert(Find(group.Leader), { .Leader = group.Leader,
                                        .Others = { group.Others.begin(), group.Others.end() },
                                        .Buoyancy = group.Buoyancy });
}

void BodyGroups::Forget(PhysicsBodyId body)
{
    const auto known = Leaders.find(body);
    if (known == Leaders.end())
        return;
    const auto group = Groups.begin() + (Find(known->second) - Groups.cbegin());
    Leaders.erase(known);
    if (group->Leader != body)
    {
        std::erase(group->Others, body);
        return;
    }
    for (const PhysicsBodyId other : group->Others)
        Leaders.erase(other);
    Groups.erase(group);
}

BodyGroup BodyGroups::Of(PhysicsBodyId body) const
{
    const auto known = Leaders.find(body);
    return known != Leaders.end() ? At(static_cast<std::size_t>(Find(known->second) - Groups.begin()))
                                  : BodyGroup{ .Leader = body };
}

PhysicsBodyId BodyGroups::LeaderOf(PhysicsBodyId body) const
{
    const auto known = Leaders.find(body);
    return known != Leaders.end() ? known->second : body;
}

BodyGroup BodyGroups::At(std::size_t index) const
{
    const Held& group = Groups[index];
    return { .Leader = group.Leader, .Others = group.Others, .Buoyancy = group.Buoyancy };
}

std::vector<BodyGroups::Held>::const_iterator BodyGroups::Find(PhysicsBodyId leader) const
{
    return std::ranges::lower_bound(Groups, leader.Value, {}, kByLeader);
}
