#include <logic/graph/LogicGraph.h>

#include <ecs/World.h>
#include <logic/graph/LogicGraphProgress.h>

#include <utility>

void ComponentTraits<LogicGraph>::OnAdd(LogicGraph& graph, World& world, EntityId entity)
{
    SchemaAssetOwnership<LogicGraph>::OnAdd(graph, world, entity);
    if (LogicGraphPlacements* placements = world.TryGetResource<LogicGraphPlacements>())
    {
        placements->Settings.Retain(graph.Settings);
        ++placements->Changes;
    }
}

void ComponentTraits<LogicGraph>::OnRemove(const LogicGraph& graph, World& world, EntityId entity)
{
    if (LogicGraphPlacements* placements = world.TryGetResource<LogicGraphPlacements>())
    {
        placements->Settings.Release(graph.Settings);
        ++placements->Changes;
    }
    if (LogicGraphProgress* progress = world.TryGetResource<LogicGraphProgress>())
    {
        progress->Loaded.erase(entity);
        progress->Running.erase(entity);
    }
    SchemaAssetOwnership<LogicGraph>::OnRemove(graph, world, entity);
}

LogicGraphPlacements& LogicGraphPlacementsOf(World& world)
{
    return world.EnsureResource<LogicGraphPlacements>();
}

std::span<const AuthoredParameterValue> LogicGraphSettingsOf(const World& world, const LogicGraph& graph)
{
    const LogicGraphPlacements* placements = world.TryGetResource<LogicGraphPlacements>();
    return placements != nullptr ? placements->Settings.Read(graph.Settings) : std::span<const AuthoredParameterValue>{};
}

void SetLogicGraphSettings(World& world, EntityId entity, std::span<const AuthoredParameterValue> settings)
{
    const LogicGraph* placed = std::as_const(world).TryGetIfRegistered<LogicGraph>(entity);
    if (placed == nullptr)
        return;
    LogicGraph set = *placed;
    set.Settings = LogicGraphPlacementsOf(world).Settings.Make(settings);
    world.ReplaceComponent<LogicGraph>(entity, set);
}
