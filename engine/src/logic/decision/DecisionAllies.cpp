#include <logic/decision/DecisionAllies.h>

#include <ecs/World.h>
#include <logic/decision/DecisionAgent.h>
#include <perception/PerceptionVocabulary.h>

#include <algorithm>
#include <cassert>
#include <limits>
#include <utility>

namespace
{
    // Those left stay in the order of their entities. Returns how many went.
    std::size_t KeepNearestTo(const Vec3d& centre, std::vector<DecisionAlly>& allies)
    {
        if (allies.size() <= kMostDecisionAllies)
            return 0;
        const std::size_t leftOut = allies.size() - kMostDecisionAllies;
        std::ranges::nth_element(allies, allies.begin() + kMostDecisionAllies, {}, [&](const DecisionAlly& ally) {
            return std::pair((ally.At - centre).SqrMagnitude(), ally.Entity);
        });
        allies.resize(kMostDecisionAllies);
        std::ranges::sort(allies, {}, &DecisionAlly::Entity);
        return leftOut;
    }

    void MarkSeenBy(const World& world, EntityId target, std::vector<DecisionAlly>& allies)
    {
        for (DecisionAlly& ally : allies)
            if (Sees(world, target, ally.Entity))
                ally.View = AllyView::Seen;
    }

    // Another of its group, within the asker's radius.
    [[nodiscard]] bool StandsWith(const DecisionAllies::Member& member, const DecisionAllies::Member& asker)
    {
        return member.Group == asker.Group && member.Entity != asker.Entity
            && (asker.AllyRadius <= 0.0f || (member.At - asker.At).Magnitude() <= asker.AllyRadius);
    }
}

bool AllyFilter::Passes(const DecisionAlly& ally) const
{
    return (Kind == AllyKind::Any || Kind == ally.Kind) && (View == AllyView::Any || View == ally.View)
        && (TargetWithin <= 0.0f || ally.TargetDistance <= TargetWithin);
}

void DecisionAllies::BeginPass()
{
    Members.clear();
    LeftOutThisPass = 0;
    Forget();
    Deciding = true;
}

void DecisionAllies::Add(const Member& member)
{
    assert(Members.empty() || Members.back().Entity < member.Entity);
    Members.push_back(member);
}

void DecisionAllies::EndPass()
{
    Forget();
    Deciding = false;
}

void DecisionAllies::Forget()
{
    Asker = {};
    Gathered.clear();
}

std::uint32_t DecisionAllies::MembersOf(GameplayTagId group) const
{
    return group.IsValid() ? static_cast<std::uint32_t>(std::ranges::count(Members, group, &Member::Group)) : 0;
}

std::span<const DecisionAlly> DecisionAllies::Of(const World& world, EntityId agent) const
{
    if (!Deciding || Asker != agent)
        Gather(world, agent);
    return Gathered;
}

void DecisionAllies::Gather(const World& world, EntityId agent) const
{
    Asker = agent;
    Gathered.clear();
    const auto asker = std::ranges::lower_bound(Members, agent, {}, &Member::Entity);
    const DecisionAgent* decision = world.TryGetIfRegistered<DecisionAgent>(agent);
    if (asker == Members.end() || asker->Entity != agent || !asker->Group.IsValid() || decision == nullptr)
        return;
    constexpr float kNowhere = std::numeric_limits<float>::infinity();
    for (const Member& member : Members)
    {
        const DecisionAgent* theirs = StandsWith(member, *asker) ? world.TryGet<DecisionAgent>(member.Entity) : nullptr;
        if (theirs == nullptr || !theirs->Engaged)
            continue;
        Gathered.push_back({ .Entity = member.Entity,
                             .At = member.At,
                             .Place = theirs->HasDestination ? theirs->Destination : member.At,
                             .TargetDistance = decision->Engaged ? (member.At - decision->ContactPosition).Magnitude()
                                                                 : kNowhere,
                             .Kind = member.Profile == asker->Profile ? AllyKind::Own : AllyKind::Other,
                             .SecondsSinceSeen = theirs->SecondsSinceSeen });
    }
    const std::size_t leftOut = KeepNearestTo(asker->At, Gathered);
    if (Deciding)
        LeftOutThisPass += leftOut;
    MarkSeenBy(world, decision->Target, Gathered);
}

std::span<const DecisionAlly> AlliesOf(const World& world, EntityId agent)
{
    const DecisionAllies* allies = world.TryGetResource<DecisionAllies>();
    return allies != nullptr ? allies->Of(world, agent) : std::span<const DecisionAlly>{};
}

std::optional<float> SecondsSinceGroupSaw(const World& world, EntityId agent)
{
    const DecisionAgent* decision = world.TryGetIfRegistered<DecisionAgent>(agent);
    if (decision == nullptr)
        return std::nullopt;
    float seconds = decision->SecondsSinceSeen;
    for (const DecisionAlly& ally : AlliesOf(world, agent))
        seconds = std::min(seconds, ally.SecondsSinceSeen);
    return seconds;
}

const DecisionAlly* AllyNearestTarget(std::span<const DecisionAlly> allies, const AllyFilter& filter)
{
    const DecisionAlly* nearest = nullptr;
    float least = std::numeric_limits<float>::infinity();
    for (const DecisionAlly& ally : allies)
        if (filter.Passes(ally) && ally.TargetDistance < least)
        {
            nearest = &ally;
            least = ally.TargetDistance;
        }
    return nearest;
}
