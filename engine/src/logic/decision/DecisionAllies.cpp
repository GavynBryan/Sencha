#include <logic/decision/DecisionAllies.h>

#include <ecs/World.h>
#include <logic/decision/DecisionAgent.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace
{
    void MarkSeenBy(const World& world, EntityId target, std::vector<DecisionAlly>& allies)
    {
        const PerceptionFrame* frame = world.TryGetResource<PerceptionFrame>();
        const PerceptionSenses* senses = world.TryGetResource<PerceptionSenses>();
        const SenseScan* scan = frame != nullptr && senses != nullptr && world.IsAlive(target)
            ? frame->ScanOf(target, senses->Sight)
            : nullptr;
        if (scan == nullptr)
            return;
        const auto seen = frame->ObservationsOf(*scan);
        for (DecisionAlly& ally : allies)
            if (std::ranges::find(seen, ally.Entity, &Observation::Subject) != seen.end())
                ally.View = AllyView::Seen;
    }

    void KeepNearestTo(const Vec3d& centre, std::vector<DecisionAlly>& allies)
    {
        if (allies.size() <= kMostDecisionAllies)
            return;
        std::ranges::sort(allies, {}, [&](const DecisionAlly& ally) {
            return std::pair((ally.At - centre).SqrMagnitude(), ally.Entity);
        });
        allies.resize(kMostDecisionAllies);
        std::ranges::sort(allies, {}, &DecisionAlly::Entity);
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
    for (const Member& member : Members)
    {
        if (member.Group != asker->Group || member.Entity == agent
            || (asker->AllyRadius > 0.0f && (member.At - asker->At).Magnitude() > asker->AllyRadius))
            continue;
        const DecisionAgent* theirs = world.TryGet<DecisionAgent>(member.Entity);
        if (theirs == nullptr || !theirs->Engaged)
            continue;
        Gathered.push_back({ .Entity = member.Entity,
                             .At = member.At,
                             .Place = theirs->HasDestination ? theirs->Destination : member.At,
                             .TargetDistance = (member.At - decision->ContactPosition).Magnitude(),
                             .Kind = member.Profile == asker->Profile ? AllyKind::Own : AllyKind::Other,
                             .SecondsSinceSeen = theirs->SecondsSinceSeen });
    }
    KeepNearestTo(asker->At, Gathered);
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
    for (const DecisionAlly& ally : allies)
        if (filter.Passes(ally) && (nearest == nullptr || ally.TargetDistance < nearest->TargetDistance))
            nearest = &ally;
    return nearest;
}
