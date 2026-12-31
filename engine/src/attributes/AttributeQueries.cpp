#include <attributes/AttributeQueries.h>

#include <attributes/AttributeFraction.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <ecs/World.h>

std::optional<float> AttributeQueries::Fraction(EntityId target, std::string_view attribute) const
{
    const AttributeRegistry* registry = Entities.TryGetResource<AttributeRegistry>();
    return registry != nullptr ? AttributeFraction(Entities, target, registry->FindAttribute(attribute)) : std::nullopt;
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
