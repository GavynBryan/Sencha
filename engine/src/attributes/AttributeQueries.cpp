#include <attributes/AttributeQueries.h>

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <ecs/World.h>

#include <algorithm>
#include <string_view>

bool AuthoredValueTraits<AttributeId>::DecodeIn(const World& world, const AuthoredValue& value, AttributeId& out)
{
    const AttributeRegistry* registry = world.TryGetResource<AttributeRegistry>();
    std::string_view name;
    if (registry == nullptr || !value.TryGetString(name))
        return false;
    out = registry->FindAttribute(name);
    return out.IsValid();
}

std::optional<float> AttributeQueries::Fraction(EntityId target, AttributeId attribute) const
{
    const AttributeRegistry* registry = Entities.TryGetResource<AttributeRegistry>();
    const AttributeSet* held = Entities.TryGetIfRegistered<AttributeSet>(target);
    if (registry == nullptr || held == nullptr)
        return std::nullopt;
    const AttributeId bound = registry->Bounds(attribute).Upper;
    if (!held->Has(attribute) || !held->Has(bound))
        return std::nullopt;
    const float most = held->GetCurrent(bound);
    return most > 0.0f ? std::clamp(held->GetCurrent(attribute) / most, 0.0f, 1.0f) : 0.0f;
}

std::optional<float> AttributeQueries::Value(EntityId target, AttributeId attribute) const
{
    const AttributeSet* held = Entities.TryGetIfRegistered<AttributeSet>(target);
    return held != nullptr && held->Has(attribute) ? std::optional<float>(held->GetCurrent(attribute)) : std::nullopt;
}
