#include <attributes/AttributeResolve.h>

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
float WithinUpperFirst(float value, float lower, float upper)
{
    return std::min(std::max(value, lower), upper);
}

void ClampToRange(const AttributeRegistry& registry, AttributeSet& set)
{
    for (int i = 0; i < set.Count; ++i)
    {
        const AttributeId id = set.Ids[i];
        if (std::isnan(set.Base[i]))
            set.Base[i] = registry.DefaultBase(id);
        if (std::isnan(set.Current[i]))
            set.Current[i] = set.Base[i];
        set.Base[i] = registry.Clamp(id, set.Base[i]);
        set.Current[i] = registry.Clamp(id, set.Current[i]);
    }
}

void ClampToBounds(const AttributeRegistry& registry, AttributeSet& set)
{
    for (const AttributeId id : registry.BoundOrder())
    {
        float* base = set.BasePtr(id);
        if (base == nullptr)
            continue;
        const AttributeBounds bounds = registry.Bounds(id);
        // Each bound is held to the attribute's own range first, so that range always holds.
        const float lower = registry.Clamp(id, set.Has(bounds.Lower) ? set.GetCurrent(bounds.Lower) : registry.Min(id));
        const float upper = registry.Clamp(id, set.Has(bounds.Upper) ? set.GetCurrent(bounds.Upper) : registry.Max(id));
        *base = WithinUpperFirst(*base, lower, upper);
        float* current = set.CurrentPtr(id);
        *current = WithinUpperFirst(*current, lower, upper);
    }
}

template <typename Visit>
void VisitAttributeSets(
    World& world,
    const StoragePartitionSet* partitions,
    Visit&& visit)
{
    if (!world.IsRegistered<AttributeSet>())
        return;

    Query<Write<AttributeSet>> query(world);
    const auto process = [&](auto& view)
    {
        auto sets = view.template Write<AttributeSet>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            visit(sets[i]);
    };

    if (partitions != nullptr)
        query.ForEachChunkIn(*partitions, process);
    else
        query.ForEachChunk(process);
}
} // namespace

void ResetAttributesToBase(World& world)
{
    VisitAttributeSets(world, nullptr, [](AttributeSet& set)
    {
        for (int i = 0; i < set.Count; ++i)
            set.Current[i] = set.Base[i];
    });
}

void ResetAttributesToBase(
    World& world,
    const StoragePartitionSet& partitions)
{
    VisitAttributeSets(world, &partitions, [](AttributeSet& set)
    {
        for (int i = 0; i < set.Count; ++i)
            set.Current[i] = set.Base[i];
    });
}

void ClampAttributeSet(const AttributeRegistry& registry, AttributeSet& set)
{
    ClampToRange(registry, set);
    ClampToBounds(registry, set);
}

void ClampAttributes(World& world)
{
    const AttributeRegistry* registry =
        std::as_const(world).TryGetResource<AttributeRegistry>();
    if (registry == nullptr)
        return;

    VisitAttributeSets(world, nullptr, [registry](AttributeSet& set) { ClampAttributeSet(*registry, set); });
}

void ClampAttributes(
    World& world,
    const StoragePartitionSet& partitions)
{
    const AttributeRegistry* registry =
        std::as_const(world).TryGetResource<AttributeRegistry>();
    if (registry == nullptr)
        return;

    VisitAttributeSets(world, &partitions, [registry](AttributeSet& set) { ClampAttributeSet(*registry, set); });
}

void ResolveAttributes(World& world)
{
    ResetAttributesToBase(world);
    ClampAttributes(world);
}

void ResolveAttributes(
    World& world,
    const StoragePartitionSet& partitions)
{
    ResetAttributesToBase(world, partitions);
    ClampAttributes(world, partitions);
}
