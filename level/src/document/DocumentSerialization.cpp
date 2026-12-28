#include "DocumentSerialization.h"

#include "scene_source/Json5Convert.h"

#include "DecalComponent.h"
#include "EditorScene.h"
#include "EntityNameComponent.h"
#include "NoteComponent.h"

#include <core/serialization/Archive.h>
#include <core/serialization/JsonArchive.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/IComponentSerializer.h>
#include <world/serialization/SceneFieldCodec.h>
#include <world/serialization/SceneFormat.h>
#include <zone/WorldPartitionIds.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_set>

// An editor id persists as its raw u32: a BrushId names a mesh EditorDocument
// serializes as a sidecar (03-§5), a CleanupGroupId one of the level's cleanup
// groups. Must be visible before the components holding them are instantiated.
template <typename Id>
struct RawEditorIdCodec
{
    static bool Save(IWriteArchive& archive, std::string_view key, Id value, SceneSerializationContext&)
    {
        archive.Field(key, static_cast<std::uint32_t>(value.Value));
        return archive.Ok();
    }

    static bool Load(IReadArchive& archive, std::string_view key, Id& value, SceneSerializationContext&)
    {
        std::uint32_t raw = 0;
        archive.Field(key, raw);
        value = Id{ raw };
        return archive.Ok();
    }
};

template <>
struct SceneFieldCodec<BrushId> : RawEditorIdCodec<BrushId>
{
};

template <>
struct SceneFieldCodec<CleanupGroupId> : RawEditorIdCodec<CleanupGroupId>
{
};

#include <world/serialization/SceneSerializer.h>

ComponentSerializerRegistry& EditorSceneSerializers()
{
    static ComponentSerializerRegistry instance;
    return instance;
}

namespace
{
    std::unordered_set<std::string_view>& EditorOnlyComponentKeys()
    {
        static std::unordered_set<std::string_view> keys;
        return keys;
    }

    template <typename Component>
    void RegisterEditorOnlyComponent(ComponentSerializerRegistry& serializers)
    {
        RegisterComponent<Component>(serializers);
        EditorOnlyComponentKeys().insert(TypeSchema<Component>::Name);
    }
}

bool IsEditorOnlyComponent(std::string_view jsonKey)
{
    return EditorOnlyComponentKeys().contains(jsonKey);
}

bool IsDocumentLocalComponent(std::string_view jsonKey)
{
    return jsonKey == "brush" || jsonKey == "baked_brush";
}

bool IsRetiredComponent(std::string_view jsonKey)
{
    // The spatial model's components (docs/plans/brush-subtract-and-cook-cleanup.md,
    // section 8), and the Detail tag that brush_cook's cleanup replaced.
    static constexpr std::array<std::string_view, 5> kRetired = { "space", "shell", "opening", "generated_wall",
                                                                  "detail" };
    return std::ranges::find(kRetired, jsonKey) != kRetired.end();
}

void LoadRetiredComponent(std::string_view jsonKey, EntityId entity, World& world)
{
    if (jsonKey != "detail")
        return;
    BrushCookSettings detail;
    detail.Cleanup = BrushCleanup::Detail;
    if (BrushCookSettings* settings = world.TryGet<BrushCookSettings>(entity))
        settings->Cleanup = BrushCleanup::Detail;
    else
        world.AddComponent(entity, detail);
}

void RegisterDocumentSerializers()
{
    static bool registered = false;
    if (registered)
        return;
    registered = true;

    ComponentSerializerRegistry& serializers = EditorSceneSerializers();

    // Engine components: LocalTransform, CameraComponent, StaticMeshComponent.
    RegisterEngineSceneSerializers(serializers);

    RegisterEditorOnlyComponent<BrushComponent>(serializers);
    RegisterEditorOnlyComponent<BakedBrushComponent>(serializers);
    RegisterEditorOnlyComponent<EntityNameComponent>(serializers);
    RegisterEditorOnlyComponent<BrushVolume>(serializers);
    RegisterEditorOnlyComponent<VolumeSensor>(serializers);
    RegisterEditorOnlyComponent<BrushCookSettings>(serializers);
    RegisterEditorOnlyComponent<Note>(serializers);
    RegisterEditorOnlyComponent<Decal>(serializers);
}

namespace
{
    std::function<void(World&)>& ModuleVocabulary()
    {
        static std::function<void(World&)> install;
        return install;
    }
}

void SetEditorModuleVocabulary(std::function<void(World&)> install)
{
    ModuleVocabulary() = std::move(install);
}

void InstallEditorModuleVocabulary(World& world)
{
    if (const std::function<void(World&)>& install = ModuleVocabulary(); install)
        install(world);
}

Json5Value SerializeEntityComponents(EntityId entity, const Registry& registry,
                                     SceneSerializationContext& context)
{
    Json5Value components = Json5Value::MakeObject();
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        if (serializer->JsonKey() == "persistent_id")
            continue;
        if (!serializer->HasComponent(entity, registry))
            continue;
        JsonWriteArchive archive;
        if (!serializer->Save(archive, entity, registry.Components, context) || !archive.Ok())
            continue;
        JsonValue value = archive.TakeValue();
        if (!value.IsNull())
            components.Members.emplace_back(std::string(serializer->JsonKey()),
                                            Json5FromJson(value));
    }
    return components;
}
