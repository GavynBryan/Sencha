#include <logic/decision/DecisionAllyVocabulary.h>

#include <ecs/World.h>
#include <logic/decision/DecisionAgent.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <span>

namespace
{
    // A place nearer the target than this lies to no side of it.
    constexpr float kSideMetres = 0.5f;
    // The sum of the allies' directions is shorter than this when they lie on every side.
    constexpr float kLeastBearing = 0.1f;

    [[nodiscard]] bool RunsTagged(const World& world, EntityId agent, GameplayTagId tag)
    {
        const DecisionAgent* decision = world.TryGetIfRegistered<DecisionAgent>(agent);
        return decision != nullptr && decision->SinceTactics.IsRunning(tag);
    }

    [[nodiscard]] bool ArrivedByTagged(const World& world, EntityId agent, GameplayTagId tag, float within)
    {
        const DecisionAgent* decision = world.TryGetIfRegistered<DecisionAgent>(agent);
        const WorldTransform* at = world.TryGetIfRegistered<WorldTransform>(agent);
        return decision != nullptr && at != nullptr && decision->SinceTactics.RanUntilNow(tag)
            && HasArrived(*decision, at->Value.Position, within);
    }
}

std::optional<std::int32_t> DecisionAllyQueries::Count(EntityId agent, AllyKind kind, AllyView view,
                                                       float targetWithin) const
{
    if (Entities->TryGetIfRegistered<DecisionAgent>(agent) == nullptr)
        return std::nullopt;
    const AllyFilter filter{ .Kind = kind, .View = view, .TargetWithin = targetWithin };
    return static_cast<std::int32_t>(std::ranges::count_if(
        AlliesOf(*Entities, agent), [&](const DecisionAlly& ally) { return filter.Passes(ally); }));
}

std::optional<std::int32_t> DecisionAllyQueries::CountRunning(EntityId agent, GameplayTagId tag, AllyKind kind) const
{
    if (Entities->TryGetIfRegistered<DecisionAgent>(agent) == nullptr)
        return std::nullopt;
    const AllyFilter filter{ .Kind = kind };
    return static_cast<std::int32_t>(std::ranges::count_if(AlliesOf(*Entities, agent), [&](const DecisionAlly& ally) {
        return filter.Passes(ally) && RunsTagged(*Entities, ally.Entity, tag);
    }));
}

std::optional<float> DecisionAllyQueries::ShareArrived(EntityId agent, GameplayTagId tag, float within) const
{
    if (Entities->TryGetIfRegistered<DecisionAgent>(agent) == nullptr)
        return std::nullopt;
    const std::span<const DecisionAlly> allies = AlliesOf(*Entities, agent);
    std::ptrdiff_t arrived = std::ranges::count_if(allies, [&](const DecisionAlly& ally) {
        return ArrivedByTagged(*Entities, ally.Entity, tag, within);
    });
    if (ArrivedByTagged(*Entities, agent, tag, within))
        ++arrived;
    return static_cast<float>(arrived) / static_cast<float>(allies.size() + 1);
}

std::optional<float> DecisionAllyQueries::SecondsSinceSeen(EntityId agent) const
{
    return SecondsSinceGroupSaw(*Entities, agent);
}

std::optional<float> DecisionAllyQueries::TargetDistance(EntityId agent, AllyKind kind, AllyView view,
                                                         float targetWithin) const
{
    const DecisionAlly* nearest = AllyNearestTarget(
        AlliesOf(*Entities, agent), { .Kind = kind, .View = view, .TargetWithin = targetWithin });
    return nearest != nullptr ? std::optional(nearest->TargetDistance) : std::nullopt;
}

std::optional<Vec3d> DecisionAllyQueries::NearestTarget(EntityId agent, AllyKind kind, AllyView view,
                                                        float targetWithin) const
{
    const DecisionAlly* nearest = AllyNearestTarget(
        AlliesOf(*Entities, agent), { .Kind = kind, .View = view, .TargetWithin = targetWithin });
    return nearest != nullptr ? std::optional(nearest->At) : std::nullopt;
}

std::optional<std::vector<Vec3d>> DecisionAllyQueries::Places(EntityId agent, AllyKind kind, AllyView view,
                                                              float targetWithin) const
{
    if (Entities->TryGetIfRegistered<DecisionAgent>(agent) == nullptr)
        return std::nullopt;
    const AllyFilter filter{ .Kind = kind, .View = view, .TargetWithin = targetWithin };
    std::vector<Vec3d> places;
    for (const DecisionAlly& ally : AlliesOf(*Entities, agent))
        if (filter.Passes(ally))
            places.push_back(ally.Place);
    return places;
}

std::optional<CandidatePoint> DecisionAllyQueries::Bearing(EntityId agent) const
{
    const DecisionAgent* decision = Entities->TryGetIfRegistered<DecisionAgent>(agent);
    if (decision == nullptr || !decision->Engaged)
        return std::nullopt;
    Vec3d bearing = Vec3d::Zero();
    for (const DecisionAlly& ally : AlliesOf(*Entities, agent))
    {
        Vec3d away = ally.Place - decision->ContactPosition;
        away.Y = 0.0f;
        const float length = away.Magnitude();
        if (length >= kSideMetres)
            bearing += away / length;
    }
    if (bearing.Magnitude() <= kLeastBearing)
        return std::nullopt;
    return CandidatePoint{ .Position = decision->ContactPosition, .Forward = bearing.Normalized() };
}
