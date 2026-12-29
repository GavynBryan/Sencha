#include "workspace/EntityTagFields.h"

#include "document/DocumentSerialization.h"

#include <ecs/World.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/NamedIdVocabulary.h>

#include <cstring>

namespace
{
GameplayTagId TagAt(const void* component, const RuntimeField& field)
{
    GameplayTagId tag;
    std::memcpy(&tag.Value, static_cast<const std::byte*>(component) + field.Offset, sizeof(tag.Value));
    return tag;
}
} // namespace

void VisitTagFields(const World& world, std::span<const EntityId> entities,
                    const std::function<void(const EntityTagField&)>& visit)
{
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        const ComponentId component = world.GetComponentIdByType(serializer->TypeId());
        if (component == InvalidComponentId)
            continue;
        for (const RuntimeField& field : serializer->RuntimeFields())
        {
            if (field.Names == nullptr || field.Names->Kind != NamedIdKind::GameplayTag)
                continue;
            for (const EntityId entity : entities)
                if (const void* held = world.GetComponentRaw(entity, component))
                    visit({ entity, *serializer, field, TagAt(held, field) });
        }
    }
}
