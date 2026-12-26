#pragma once

#include <assets/data/DataAssetHandle.h>
#include <authored/AuthoredParameters.h>
#include <core/containers/ListPool.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <logic/EntitySlots.h>
#include <logic/graph/LogicGraphDesc.h>
#include <world/ComponentAssetOwnership.h>

#include <cstdint>
#include <span>
#include <tuple>
#include <type_traits>

class World;

using LogicGraphSettingLists = ListPool<struct LogicGraphSettingListTag, AuthoredParameterValue>;

// Runs a logic graph on this entity. The graph's slots are filled from its
// EntitySlots. docs/gameplay/logic-graphs.md.
struct SENCHA_COMPONENT("sencha.logic_graph")
       SENCHA_SAVED
       SENCHA_SCHEMA("LogicGraph")
       SENCHA_SCENE_CHUNK("LGRF")
LogicGraph
{
    SENCHA_FIELD("graph")
    SENCHA_DATA_ASSET(kLogicGraphType)
    SENCHA_LABEL("Graph")
    SENCHA_TOOLTIP("The states and steps it goes through.")
    DataAssetHandle Graph{};

    // What this placement sets the graph's parameters to, in the World's LogicGraphPlacements.
    LogicGraphSettingLists::HandleType Settings{};
};

static_assert(std::is_trivially_copyable_v<LogicGraph>);

#if !defined(SENCHA_CODEGEN)
#  include <logic/graph/LogicGraph.sencha.h>
#endif

// Owns one reference to its graph asset, and one to its settings.
template <>
struct ComponentTraits<LogicGraph> : SchemaAssetOwnership<LogicGraph>
{
    // Where its slots are filled.
    using DerivedComponents = std::tuple<EntitySlots>;

    static void OnAdd(LogicGraph& graph, World& world, EntityId entity);
    static void OnRemove(const LogicGraph& graph, World& world, EntityId entity);
};

// The settings each placement gives, and whether any placement has come or gone.
struct LogicGraphPlacements
{
    LogicGraphSettingLists Settings;
    // Counts every LogicGraph added, removed and loaded over. Never 0, so what was placed before anything looked is seen.
    std::uint64_t Changes = 1;
};

// The World's, created on first use.
[[nodiscard]] LogicGraphPlacements& LogicGraphPlacementsOf(World& world);

[[nodiscard]] std::span<const AuthoredParameterValue> LogicGraphSettingsOf(const World& world, const LogicGraph& graph);
// Nothing for an entity that runs no graph.
void SetLogicGraphSettings(World& world, EntityId entity, std::span<const AuthoredParameterValue> settings);
