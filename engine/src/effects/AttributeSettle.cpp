#include <effects/AttributeSettle.h>

#include "AttributeWatch.h"
#include "EffectPassState.h"

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/SimulationAuthority.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace
{
using Row = AttributeWatch::Row;

bool RowBefore(const Row& row, std::tuple<EntityId, AttributeId> key)
{
    return std::tie(row.Entity, row.Attribute) < key;
}

AttributeWatch& WatchOf(World& world)
{
    if (AttributeWatch* watch = world.TryGetResource<AttributeWatch>())
        return *watch;
    return world.AddResource<AttributeWatch>();
}

// Made from `settled` when the watch has not met the attribute.
Row& FindOrAddRow(AttributeWatch& watch, EntityId entity, AttributeId attribute, float settled)
{
    const auto key = std::tuple(entity, attribute);
    auto at = std::lower_bound(watch.Rows.begin(), watch.Rows.end(), key, RowBefore);
    if (at == watch.Rows.end() || at->Entity != entity || at->Attribute != attribute)
        at = watch.Rows.insert(at, Row{ .Entity = entity, .Attribute = attribute, .Settled = settled, .Seen = false });
    return *at;
}

// Falling passes the highest threshold first, rising the lowest.
void Cross(AttributeWatch& watch, EntityId entity, AttributeId attribute, std::span<const float> thresholds,
           float before, float after)
{
    const auto report = [&](float threshold, bool fell) {
        watch.Crossings.push_back({ .Entity = entity, .Attribute = attribute, .Threshold = threshold,
                                    .Before = before, .After = after, .Fell = fell, .Instigator = {} });
    };
    if (after < before)
    {
        for (auto threshold = thresholds.rbegin(); threshold != thresholds.rend(); ++threshold)
            if (before > *threshold && after <= *threshold)
                report(*threshold, true);
    }
    else if (after > before)
    {
        for (const float threshold : thresholds)
            if (before <= threshold && after > threshold)
                report(threshold, false);
    }
}

void CompareWatched(World& world, const StoragePartitionSet& partitions, const AttributeRegistry& registry,
                    AttributeWatch& watch)
{
    watch.Sets.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        const auto rows = view.template Read<AttributeSet>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            for (int slot = 0; slot < rows[i].Count; ++slot)
            {
                const AttributeId attribute = rows[i].Ids[slot];
                const std::span<const float> thresholds = registry.Thresholds(attribute);
                if (thresholds.empty())
                    continue;
                const float value = rows[i].Current[slot];
                Row& row = FindOrAddRow(watch, view.Entity(i), attribute, value);
                row.Seen = true;
                // Not a reading: what it last settled at stands.
                if (!std::isfinite(value))
                    continue;
                Cross(watch, row.Entity, attribute, thresholds, row.Settled, value);
                row.Settled = value;
            }
    });
}

// Rows of entities gone, and of active ones no longer holding the attribute.
// A dormant zone's entities keep theirs.
void Forget(World& world, const StoragePartitionSet& partitions, AttributeWatch& watch)
{
    std::erase_if(watch.Rows, [&](const Row& row) {
        return !row.Seen && (!world.IsAlive(row.Entity) || partitions.Contains(world.GetEntityPartition(row.Entity)));
    });
    for (Row& row : watch.Rows)
        row.Seen = false;
}

void NameInstigators(World& world, AttributeWatch& watch)
{
    const std::vector<EffectCause>& causes = PassStateOf(world).Causes;
    for (AttributeCrossing& crossing : watch.Crossings)
    {
        const auto cause = std::ranges::find_if(causes, [&](const EffectCause& noted) {
            return noted.Target == crossing.Entity && noted.Attribute == crossing.Attribute
                && noted.Lowered == crossing.Fell;
        });
        if (cause != causes.end())
            crossing.Instigator = cause->Instigator;
    }
}
} // namespace

void SeedAttributeWatch(World& world, EntityId entity, const AttributeSet& set, const AttributeRegistry& registry)
{
    AttributeWatch& watch = WatchOf(world);
    for (int slot = 0; slot < set.Count; ++slot)
        if (!registry.Thresholds(set.Ids[slot]).empty() && std::isfinite(set.Current[slot]))
            (void)FindOrAddRow(watch, entity, set.Ids[slot], set.Current[slot]);
}

std::span<const AttributeCrossing> SettleAttributes(World& world, const StoragePartitionSet& partitions)
{
    // A client keeps what it is sent, so what it changed waits for the authority's word.
    if (IsSimulationAuthority(world))
        ResolveUnresolvedTargets(world, partitions);
    else
        PassStateOf(world).Unresolved.clear();
    const AttributeRegistry* registry = std::as_const(world).TryGetResource<AttributeRegistry>();
    AttributeWatch* existing = world.TryGetResource<AttributeWatch>();
    if (registry == nullptr || !registry->WatchesThresholds() || !world.IsRegistered<AttributeSet>())
    {
        if (existing != nullptr)
            existing->Crossings.clear();
        PassStateOf(world).Causes.clear();
        return existing != nullptr ? std::span<const AttributeCrossing>(existing->Crossings) : std::span<const AttributeCrossing>{};
    }

    AttributeWatch& watch = existing != nullptr ? *existing : world.AddResource<AttributeWatch>();
    watch.Crossings.clear();
    CompareWatched(world, partitions, *registry, watch);
    Forget(world, partitions, watch);
    std::ranges::stable_sort(watch.Crossings, [](const AttributeCrossing& a, const AttributeCrossing& b) {
        return std::tie(a.Entity, a.Attribute) < std::tie(b.Entity, b.Attribute);
    });
    NameInstigators(world, watch);
    PassStateOf(world).Causes.clear();
    return watch.Crossings;
}

void RetryAttributeCrossing(World& world, const AttributeCrossing& crossing)
{
    AttributeWatch* watch = world.TryGetResource<AttributeWatch>();
    if (watch == nullptr)
        return;
    // Just on the side it came from, so only this threshold is passed again.
    const float from = crossing.Fell ? std::nextafter(crossing.Threshold, std::numeric_limits<float>::infinity())
                                     : crossing.Threshold;
    if (!std::isfinite(from))
        return;
    FindOrAddRow(*watch, crossing.Entity, crossing.Attribute, from).Settled = from;
    if (crossing.Instigator.IsValid())
        NoteCause(PassStateOf(world), { .Target = crossing.Entity, .Attribute = crossing.Attribute,
                                        .Instigator = crossing.Instigator, .Lowered = crossing.Fell });
}
