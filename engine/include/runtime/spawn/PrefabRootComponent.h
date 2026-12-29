#pragma once

#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <net/NetSpawnPrefab.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>

#include <optional>

class World;

// What a prefab's root is authored with, before one is made. None when the prefab does not load or its root has none.
template <typename Component>
[[nodiscard]] std::optional<Component> AuthoredPrefabRoot(INetPrefabSpawner& prefabs, AssetId prefab, World& world,
                                                          LoggingProvider& logging)
{
    const JsonValue* const record = prefabs.RootComponent(prefab, ResolveComponentTypeId<Component>());
    if (record == nullptr)
        return std::nullopt;
    SceneSerializationContext context(logging);
    JsonReadArchive archive(*record);
    Component component;
    if (!SceneComponentSerialization::LoadFields(archive, component, context, &world))
        return std::nullopt;
    return component;
}
