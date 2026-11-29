#include "EntitySnapshot.h"

#include "brush/BrushModifierSerialization.h"
#include "document/DocumentSerialization.h"

#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/registry/Registry.h>
#include <world/serialization/SceneSerializer.h>

#include <core/hash/ContentHash.h>
#include <core/json/JsonStringify.h>

#include <string>
#include <utility>

std::uint64_t DigestOf(const EntitySnapshot& snapshot)
{
    std::string text = JsonStringify(snapshot.Components);
    if (snapshot.Brush)
        text += JsonStringify(BrushRecordToJson(*snapshot.Brush));
    text += snapshot.ParentId.IsValid() ? PersistentEntityIdToString(snapshot.ParentId) : std::string("-");
    text += snapshot.Hidden ? 'h' : '-';
    text += snapshot.Locked ? 'l' : '-';
    return HashBytes64(text);
}

namespace
{
IComponentSerializer& IdentitySerializer()
{
    IComponentSerializer* serializer =
        EditorSceneSerializers().FindByType(ResolveComponentTypeId<PersistentIdComponent>());
    return *serializer;
}

JsonValue* IdentityMember(JsonValue& components, std::string_view key)
{
    for (auto& [name, value] : components.AsObject())
        if (name == key)
            return &value;
    return nullptr;
}
} // namespace

PersistentEntityId SnapshotIdentity(const EntitySnapshot& snapshot)
{
    if (!snapshot.Components.IsObject())
        return {};
    IComponentSerializer& serializer = IdentitySerializer();
    const JsonValue* recorded = snapshot.Components.Find(serializer.JsonKey());
    if (recorded == nullptr)
        return {};
    Registry registry;
    serializer.RegisterStorage(registry);
    const EntityId entity = registry.Components.CreateEntity();
    LoggingProvider silent;
    SceneSerializationContext context(silent);
    JsonReadArchive archive(*recorded);
    if (!serializer.Load(archive, entity, registry, context))
        return {};
    const PersistentIdComponent* id = registry.Components.TryGet<PersistentIdComponent>(entity);
    return id != nullptr ? id->Id : PersistentEntityId{};
}

void SetSnapshotIdentity(EntitySnapshot& snapshot, PersistentEntityId identity)
{
    if (!snapshot.Components.IsObject())
        return;
    IComponentSerializer& serializer = IdentitySerializer();
    Registry registry;
    serializer.RegisterStorage(registry);
    const EntityId entity = registry.Components.CreateEntity();
    registry.Components.AddComponent(entity, PersistentIdComponent{ identity });
    LoggingProvider silent;
    SceneSerializationContext context(silent);
    JsonWriteArchive archive;
    if (!serializer.Save(archive, entity, registry.Components, context) || !archive.Ok())
        return;
    if (JsonValue* existing = IdentityMember(snapshot.Components, serializer.JsonKey()))
        *existing = archive.TakeValue();
    else
        snapshot.Components.AsObject().emplace_back(std::string(serializer.JsonKey()), archive.TakeValue());
}

