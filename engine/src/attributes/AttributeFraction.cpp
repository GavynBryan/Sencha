#include <attributes/AttributeFraction.h>

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <ecs/World.h>

#include <algorithm>

std::optional<float> AttributeFraction(const World& world, EntityId target, AttributeId attribute)
{
    const AttributeRegistry* registry = world.TryGetResource<AttributeRegistry>();
    const AttributeSet* held = world.TryGetIfRegistered<AttributeSet>(target);
    if (registry == nullptr || held == nullptr)
        return std::nullopt;
    const AttributeId bound = registry->Bounds(attribute).Upper;
    if (!held->Has(attribute) || !held->Has(bound))
        return std::nullopt;
    const float most = held->GetCurrent(bound);
    return most > 0.0f ? std::clamp(held->GetCurrent(attribute) / most, 0.0f, 1.0f) : 0.0f;
}
