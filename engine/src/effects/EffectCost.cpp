#include <effects/EffectCost.h>

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <effects/EffectDefinition.h>
#include <effects/EffectRegistry.h>

#include <ecs/World.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
struct AttributeDelta
{
    AttributeId Attribute;
    float Delta = 0.0f;
    EffectId First;
};

bool IsInstantCost(const EffectDefinition& def)
{
    if (def.Duration != EffectDuration::Instant)
        return false;
    for (const EffectModifier& modifier : def.Modifiers)
        if (modifier.Op != ModifierOp::Add)
            return false;
    return true;
}

// Zero, the attribute's minimum or its lower bound's Current, whichever is highest.
float CostFloor(const AttributeRegistry& attributes, const AttributeSet& set, AttributeId attribute)
{
    const AttributeId lowerBound = attributes.Bounds(attribute).Lower;
    return std::max({ 0.0f, attributes.Min(attribute), set.Has(lowerBound) ? set.GetCurrent(lowerBound) : 0.0f });
}
} // namespace

namespace
{
EffectCostCheck CheckTarget(const World& world, EntityId target, std::span<const EffectCostRow> costs)
{
    const EffectRegistry* effects = world.TryGetResource<EffectRegistry>();
    const AttributeRegistry* attributes = world.TryGetResource<AttributeRegistry>();
    const AttributeSet* set = world.IsAlive(target) && world.IsRegistered<AttributeSet>()
                                ? world.TryGet<AttributeSet>(target)
                                : nullptr;

    // Every attribute a cost names is in the target's set, so the set's capacity
    // bounds the distinct attributes.
    std::array<AttributeDelta, AttributeSet::Capacity> deltas{};
    std::size_t deltaCount = 0;

    for (const EffectCostRow& row : costs)
    {
        if (row.Target != target)
            continue;
        const EffectDefinition* def = effects != nullptr ? effects->Get(row.Effect) : nullptr;
        if (def == nullptr)
            return { .Status = EffectCostStatus::DefinitionMissing, .Target = target, .Effect = row.Effect };
        if (!IsInstantCost(*def))
            return { .Status = EffectCostStatus::NotAnInstantCost, .Target = target, .Effect = row.Effect };
        if (set == nullptr)
            return { .Status = EffectCostStatus::AttributeSetMissing, .Target = target, .Effect = row.Effect };

        for (const EffectModifier& modifier : def->Modifiers)
        {
            if (attributes == nullptr || !attributes->IsKnown(modifier.Attr) || !set->Has(modifier.Attr))
                return { .Status = EffectCostStatus::AttributeMissing, .Target = target, .Effect = row.Effect,
                         .Attribute = modifier.Attr };

            std::size_t slot = 0;
            while (slot < deltaCount && deltas[slot].Attribute != modifier.Attr)
                ++slot;
            if (slot == deltaCount)
                deltas[deltaCount++] = { modifier.Attr, 0.0f, row.Effect };
            deltas[slot].Delta += modifier.Magnitude;
        }
    }

    for (std::size_t i = 0; i < deltaCount; ++i)
    {
        const AttributeDelta& delta = deltas[i];
        if (delta.Delta >= 0.0f)
            continue;
        const float available = set->GetBase(delta.Attribute) - CostFloor(*attributes, *set, delta.Attribute);
        if (available < -delta.Delta)
            return { .Status = EffectCostStatus::Insufficient,
                     .Target = target,
                     .Effect = delta.First,
                     .Attribute = delta.Attribute,
                     .Needed = -delta.Delta,
                     .Available = available };
    }
    return {};
}
} // namespace

EffectCostCheck CheckEffectCosts(const World& world, std::span<const EffectCostRow> costs)
{
    for (std::size_t i = 0; i < costs.size(); ++i)
    {
        const bool seen = std::any_of(costs.begin(), costs.begin() + static_cast<std::ptrdiff_t>(i),
                                      [&](const EffectCostRow& earlier) { return earlier.Target == costs[i].Target; });
        if (seen)
            continue;
        if (const EffectCostCheck check = CheckTarget(world, costs[i].Target, costs); !check.Affordable())
            return check;
    }
    return {};
}
