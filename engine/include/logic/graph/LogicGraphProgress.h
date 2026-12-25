#pragma once

#include <authored/AuthoredOccurrence.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <logic/graph/LogicGraphSnapshot.h>

#include <cstdint>
#include <optional>
#include <unordered_map>

class VerbDispatcher;
class World;

// How far each LogicGraph of a World has got: where a save finds it, and where a load
// leaves it for the graph to go on from. docs/gameplay/logic-graphs.md, "Remembering".
struct LogicGraphProgress
{
    // The events of loaded graphs. First, since everything below may hold some.
    AuthoredOccurrencePool Recalled;
    // LogicGraphSystem's, by entity. A run is here for as long as it stands.
    std::unordered_map<EntityId, const LogicGraphRun*, EntityIdHash> Running;
    // What they hold leases through; set while any runs.
    VerbDispatcher* Verbs = nullptr;
    // Until the graph next runs, or its component goes, with what was announced to it since.
    std::unordered_map<EntityId, LogicGraphSnapshot, EntityIdHash> Loaded;
    // The last one that ran.
    std::int64_t Tick = 0;
};

// The World's, created on first use.
[[nodiscard]] LogicGraphProgress& LogicGraphProgressOf(World& world);

// Nothing for a graph that has not begun.
[[nodiscard]] std::optional<JsonValue> SavedLogicGraphProgress(const World& world, EntityId entity);
// False when it does not read, and the graph then starts from its beginning.
bool LoadLogicGraphProgress(World& world, EntityId entity, const JsonValue& saved);
// The graph starts from its beginning, if it had got anywhere.
void ForgetLogicGraphProgress(World& world, EntityId entity);
