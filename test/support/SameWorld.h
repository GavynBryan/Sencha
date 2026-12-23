#pragma once

#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <tuple>

// Whether two manifests agree in every member. The bindings below stop compiling when a member is added.

[[nodiscard]] inline auto FieldsOf(const AssetRef& ref)
{
    return std::tie(ref.Type, ref.Path, ref.Id);
}

[[nodiscard]] inline bool SameZone(const ZoneHeader& a, const ZoneHeader& b)
{
    const auto fields = [](const ZoneHeader& zone) {
        const auto& [id, name, graph, scene, bounds, overridden, cooked, hash, docks, links] = zone;
        return std::tuple_cat(std::tie(id, name, graph, scene, bounds, overridden, hash, docks, links), FieldsOf(cooked));
    };
    return fields(a) == fields(b);
}

[[nodiscard]] inline bool SameWorld(const WorldPartitionManifest& a, const WorldPartitionManifest& b)
{
    const auto fields = [](const WorldPartitionManifest& world) {
        const auto& [id, name, start, scene, cooked, hash, presentation, graphs, zones, transitions, docks, links] = world;
        return std::tuple_cat(std::tie(id, name, start, scene, hash, presentation, graphs, transitions, docks, links),
                              FieldsOf(cooked));
    };
    return fields(a) == fields(b) && std::ranges::equal(a.Zones, b.Zones, SameZone);
}
