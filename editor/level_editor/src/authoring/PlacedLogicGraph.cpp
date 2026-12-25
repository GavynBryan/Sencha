#include "PlacedLogicGraph.h"

#include "document/WorldDocument.h"

#include <assets/runtime/RuntimeAssets.h>
#include <ecs/World.h>
#include <logic/graph/LogicGraph.h>

std::optional<LogicGraphInterface> PlacedLogicGraphInterface(const WorldDocument& world, const World& components,
                                                             EntityId entity)
{
    const RuntimeAssets* assets = world.AssetEnvironment();
    const LogicGraph* placed = components.TryGetIfRegistered<LogicGraph>(entity);
    const LogicGraphDesc* graph = assets != nullptr && placed != nullptr
        ? assets->DataAssets.TryGet<LogicGraphDesc>(placed->Graph, kLogicGraphType)
        : nullptr;
    return graph != nullptr ? std::optional(LogicGraphInterfaceOf(*graph)) : std::nullopt;
}
