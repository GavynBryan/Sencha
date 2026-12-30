#include <attributes/AttributeQueries.h>

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <ecs/World.h>

#include <algorithm>

std::optional<float> AttributeQueries::Fraction(EntityId target, std::string_view attribute) const
{
    const AttributeRegistry* registry = Entities.TryGetResource<AttributeRegistry>();
    const AttributeSet* held = Entities.TryGetIfRegistered<AttributeSet>(target);
    if (registry == nullptr || held == nullptr)
        return std::nullopt;
    const AttributeId value = registry->FindAttribute(attribute);
    const AttributeId bound = registry->Bounds(value).Upper;
    if (!held->Has(value) || !held->Has(bound))
        return std::nullopt;
    const float most = held->GetCurrent(bound);
    return most > 0.0f ? std::clamp(held->GetCurrent(value) / most, 0.0f, 1.0f) : 0.0f;
}

std::optional<float> AttributeQueries::Value(EntityId target, std::string_view attribute) const
{
    const AttributeRegistry* registry = Entities.TryGetResource<AttributeRegistry>();
    const AttributeSet* held = Entities.TryGetIfRegistered<AttributeSet>(target);
    if (registry == nullptr || held == nullptr)
        return std::nullopt;
    const AttributeId value = registry->FindAttribute(attribute);
    return held->Has(value) ? std::optional<float>(held->GetCurrent(value)) : std::nullopt;
}
