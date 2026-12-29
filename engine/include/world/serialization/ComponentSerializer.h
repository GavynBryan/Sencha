#pragma once

#include <core/handle/Handle.h>
#include <core/logging/LoggingProvider.h>
#include <core/metadata/ComponentHoldsPlacement.h>
#include <core/metadata/ComponentPersistence.h>
#include <core/metadata/ComponentPlacement.h>
#include <core/metadata/ComponentRemovable.h>
#include <core/metadata/DataSchema.h>
#include <core/metadata/SchemaVisit.h>
#include <core/metadata/TypeSchema.h>
#include <core/serialization/JsonArchive.h>
#include <world/serialization/ComponentStorageTraits.h>
#include <world/serialization/IComponentSerializer.h>
#include <world/serialization/SceneAssetFieldIo.h>
#include <world/serialization/SceneFieldCodec.h>
#include <world/serialization/WriteLoadedRow.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

namespace SceneComponentSerialization
{
    // A handle member is an asset reference, and its schema says which kind.
    // Nothing else can say it: the handle type is deliberately opaque and the
    // same Handle<Tag> shape backs every kind, so the tag on the field is the
    // only statement of what the reference means.
    template<typename FieldT>
    void AssertTagged([[maybe_unused]] const FieldT& field)
    {
        assert(field.Asset != AssetType::Unknown
               && "a handle field must declare its asset kind with .AsAsset(): "
                  "a handle has no persisted form of its own");
    }

    template<typename Component, typename FieldT>
    bool SaveField(IWriteArchive& archive,
                   const Component& component,
                   const FieldT& field,
                   const World* world,
                   SceneSerializationContext& context)
    {
        using FieldType = std::remove_cvref_t<decltype(component.*field.Ptr)>;
        if constexpr (IsHandleType<FieldType>)
        {
            AssertTagged(field);
            // An unset optional reference is written as absent, which is how LoadFields reads it.
            if (field.IsOptional && (component.*field.Ptr).IsNull())
                return archive.Ok();
            return SaveAssetField(archive, field.Name, (component.*field.Ptr).ToToken(),
                                  field.Asset, field.Arity, context);
        }
        else if constexpr (requires { SceneFieldCodec<FieldType>::Save(archive, field.Name, component.*field.Ptr, world, context); })
        {
            if constexpr (IsNamedIdField<FieldType>)
                if (!field.IsOptional && archive.IsText() && (component.*field.Ptr).Value == 0)
                {
                    // Left out, it would read back as missing, and the component with it.
                    archive.Field(field.Name, std::string_view{});
                    return archive.Ok();
                }
            return SceneFieldCodec<FieldType>::Save(archive, field.Name, component.*field.Ptr, world, context);
        }
        else
        {
            return SceneFieldCodec<FieldType>::Save(
                archive, field.Name, component.*field.Ptr, context);
        }
    }

    template<typename Component, typename FieldT>
    bool LoadField(IReadArchive& archive,
                   Component& component,
                   const FieldT& field,
                   World* world,
                   SceneSerializationContext& context)
    {
        using FieldType = std::remove_cvref_t<decltype(component.*field.Ptr)>;
        if constexpr (IsHandleType<FieldType>)
        {
            AssertTagged(field);
            std::uint64_t token = (component.*field.Ptr).ToToken();
            const bool ok = LoadAssetField(archive, field.Name, token,
                                           field.Asset, field.Arity, context);
            component.*field.Ptr = FieldType::FromToken(token);
            return ok;
        }
        else if constexpr (requires { SceneFieldCodec<FieldType>::Load(archive, field.Name, component.*field.Ptr, world, context); })
        {
            return SceneFieldCodec<FieldType>::Load(archive, field.Name, component.*field.Ptr, world, context);
        }
        else
        {
            return SceneFieldCodec<FieldType>::Load(
                archive, field.Name, component.*field.Ptr, context);
        }
    }

    template<typename FieldT>
    bool WrittenFor(const FieldT& field, SceneRecordPurpose purpose)
    {
        return purpose == SceneRecordPurpose::Save ? !field.IsUnsaved : !field.IsRuntime;
    }

    template<typename Component>
    bool SaveFields(IWriteArchive& archive,
                    const Component& component,
                    SceneSerializationContext& context,
                    const World* world = nullptr)
    {
        archive.BeginObject(std::string_view{});

        bool ok = true;
        auto fields = TypeSchema<Component>::Fields();
        std::apply([&](auto&... field)
        {
            ((ok = (!WrittenFor(field, context.Purpose) || SaveField(archive, component, field, world, context)) && ok), ...);
        }, fields);

        archive.End();
        return ok && archive.Ok();
    }

    template<typename Component>
    bool LoadFields(IReadArchive& archive,
                    Component& component,
                    SceneSerializationContext& context,
                    World* world = nullptr)
    {
        archive.BeginObject(std::string_view{});

        bool ok = true;
        auto fields = TypeSchema<Component>::Fields();
        std::apply([&](auto&... field)
        {
            (([&]
            {
                using FieldType = std::remove_cvref_t<decltype(component.*field.Ptr)>;
                if (!archive.HasField(field.Name))
                {
                    if constexpr (IsNamedIdField<FieldType>)
                    {
                        if (field.DefaultValue || field.IsOptional)
                        {
                            ok = LoadField(archive, component, field, world, context) && ok;
                            return;
                        }
                    }
                    if (field.DefaultValue)
                        component.*field.Ptr = *field.DefaultValue;
                    else if (!field.IsOptional)
                        archive.MarkMissingField(field.Name);
                    ok = archive.Ok() && ok;
                    return;
                }

                ok = LoadField(archive, component, field, world, context) && ok;
            }()), ...);
        }, fields);

        archive.End();
        return ok && archive.Ok();
    }

    template<typename Component>
    std::optional<DataFieldSchema> CompositionSchemaOf()
    {
        DataFieldSchema record = MakeDataField(DataFieldKind::Record, {}, {});
        std::apply([&](const auto&... field) {
            (([&] {
                using FieldType = std::remove_cvref_t<decltype(std::declval<Component>().*field.Ptr)>;
                if constexpr (requires { SceneFieldCodec<FieldType>::CompositionKind; })
                    record.Children.push_back(
                        MakeDataField(SceneFieldCodec<FieldType>::CompositionKind, std::string(field.Name), {}));
            }()), ...);
        }, TypeSchema<Component>::Fields());
        return record.Children.empty() ? std::nullopt : std::optional(std::move(record));
    }

    template<typename Component>
    bool HasAuthoringForm()
    {
        return std::apply([](const auto&... field) { return sizeof...(field) == 0 || (!field.IsRuntime || ...); },
                          TypeSchema<Component>::Fields());
    }

    template<typename Component>
    const std::vector<RuntimeField>& AuthoredRuntimeFieldsOf()
    {
        static const std::vector<RuntimeField> authored = [] {
            std::vector<std::string_view> runtime;
            std::apply([&](const auto&... field) { ((field.IsRuntime ? runtime.push_back(field.Name) : void()), ...); },
                       TypeSchema<Component>::Fields());
            const auto underRuntime = [&](const RuntimeField& leaf) {
                return std::ranges::any_of(runtime, [&](std::string_view name) {
                    return leaf.Name == name
                        || (leaf.Name.size() > name.size() && leaf.Name.starts_with(name) && leaf.Name[name.size()] == '.');
                });
            };
            std::vector<RuntimeField> kept;
            for (const RuntimeField& leaf : RuntimeFieldsOf<Component>())
                if (!underRuntime(leaf))
                    kept.push_back(leaf);
            return kept;
        }();
        return authored;
    }

    void AwaitEntityReferences(World& world, EntityId owner, ComponentTypeId type, const void* component,
                               std::span<const UnresolvedEntityReference> unresolved);

    template<typename FieldType>
    constexpr bool WrittenFromValue()
    {
        if constexpr (IsHandleType<FieldType>)
            return false;
        else if constexpr (requires { SceneFieldCodec<FieldType>::WrittenFromValue; })
            return SceneFieldCodec<FieldType>::WrittenFromValue;
        else
            return false;
    }

    template<typename Component>
    bool SavedFormFromRowAlone()
    {
        if constexpr (!std::is_trivially_copyable_v<Component>)
            return false;
        else
            return std::apply([](const auto&... field) {
                return (WrittenFromValue<std::remove_cvref_t<decltype(std::declval<const Component&>().*field.Ptr)>>()
                        && ...);
            }, TypeSchema<Component>::Fields());
    }

    // Drops whatever LoadFields acquired. Called once the loaded value has
    // been handed to the entity that will own it -- the component's own
    // lifecycle hooks take its reference -- and on every path where the value
    // is discarded instead. Field types that acquire nothing declare no
    // Release and are skipped.
    template<typename Component>
    void ReleaseFields(Component& component, SceneSerializationContext& context)
    {
        auto fields = TypeSchema<Component>::Fields();
        std::apply([&](auto&... field)
        {
            (([&]
            {
                using FieldType = std::remove_cvref_t<decltype(component.*field.Ptr)>;
                if constexpr (IsHandleType<FieldType>)
                {
                    std::uint64_t token = (component.*field.Ptr).ToToken();
                    ReleaseAssetField(token, field.Asset, field.Arity, context);
                    component.*field.Ptr = FieldType::FromToken(token);
                }
                else if constexpr (requires (FieldType& value) {
                                       SceneFieldCodec<FieldType>::Release(value, context);
                                   })
                {
                    SceneFieldCodec<FieldType>::Release(component.*field.Ptr, context);
                }
            }()), ...);
        }, fields);
    }
}

//=============================================================================
// ComponentSerializer
//
// Generic IComponentSerializer for any Component with a TypeSchema. Delegates
// storage access to ComponentStorageTraits<Component>.
//=============================================================================
template <typename Component>
    requires HasTypeSchema<Component>
class ComponentSerializer : public IComponentSerializer
{
    using Traits = ComponentStorageTraits<Component>;

    struct EntitiesInScope
    {
        EntitiesInScope(SceneSerializationContext& context, const World* world,
                        std::vector<UnresolvedEntityReference>* unresolved)
            : Context(context)
            , World(context.Entities)
            , Unresolved(context.Unresolved)
        {
            Context.Entities = world;
            Context.Unresolved = unresolved;
        }
        ~EntitiesInScope()
        {
            Context.Entities = World;
            Context.Unresolved = Unresolved;
        }
        EntitiesInScope(const EntitiesInScope&) = delete;
        EntitiesInScope& operator=(const EntitiesInScope&) = delete;

        SceneSerializationContext& Context;
        const ::World* World;
        std::vector<UnresolvedEntityReference>* Unresolved;
    };

public:
    ComponentTypeId TypeId() const override { return ResolveComponentTypeId<Component>(); }
    std::string_view JsonKey() const override { return TypeSchema<Component>::Name; }
    std::uint32_t BinaryChunkId() const override { return TypeSchema<Component>::SceneChunkId; }

    std::span<const RuntimeField> RuntimeFields() const override
    {
        return SceneComponentSerialization::AuthoredRuntimeFieldsOf<Component>();
    }

    std::optional<EditorVisual> GetEditorVisual() const override
    {
        return ComponentEditorVisual<Component>::Value;
    }

    bool IsRemovable() const override
    {
        return ComponentRemovable<Component>::Value;
    }

    ComponentPlacementFacts Placement() const override
    {
        return ComponentPlacement<Component>::Value;
    }

    ComponentPersistence Persistence() const override
    {
        return ComponentPersistenceOf<Component>::Value;
    }

    const DataFieldSchema* CompositionSchema() const override
    {
        static const std::optional<DataFieldSchema> schema =
            SceneComponentSerialization::CompositionSchemaOf<Component>();
        return schema.has_value() ? &*schema : nullptr;
    }

    bool SaveDefault(IWriteArchive& archive) const override
    {
        if constexpr (std::is_empty_v<Component>)
        {
            return false;
        }
        else
        {
            LoggingProvider unheard;
            SceneSerializationContext bare(unheard);
            bare.Purpose = SceneRecordPurpose::Save;
            return SceneComponentSerialization::SaveFields(archive, Component{}, bare);
        }
    }

    bool SavedFormFromRowAlone(const void* /*row*/) const override
    {
        static const bool alone = SceneComponentSerialization::SavedFormFromRowAlone<Component>();
        return alone;
    }

    bool Authorable() const override
    {
        static const bool authorable = SceneComponentSerialization::HasAuthoringForm<Component>();
        return authorable;
    }

    bool HoldsPlacement(const JsonValue& cooked) const override
    {
        if constexpr (DeclaresHoldsPlacement<Component>)
        {
            LoggingProvider unheard;
            SceneSerializationContext bare(unheard);
            JsonReadArchive archive(cooked);
            Component value{};
            const bool read = SceneComponentSerialization::LoadFields(archive, value, bare);
            SceneComponentSerialization::ReleaseFields(value, bare);
            return read && ComponentHoldsPlacement<Component>::Holds(value);
        }
        else
        {
            return false;
        }
    }

    std::vector<std::byte> DefaultBytes() const override
    {
        if constexpr (std::is_empty_v<Component>)
        {
            return {};
        }
        else
        {
            Component value{}; // C++ default member initializers
            std::vector<std::byte> bytes(sizeof(Component));
            std::memcpy(bytes.data(), &value, sizeof(Component));
            return bytes;
        }
    }

    void RegisterStorage(Registry& registry) const override
    {
        Traits::Register(registry);
    }

    bool HasComponent(EntityId entity, const Registry& registry) const override
    {
        return registry.Components.IsRegistered<Component>()
            && registry.Components.HasComponent<Component>(entity);
    }

    bool Save(IWriteArchive& archive,
              EntityId entity,
              const World& world,
              SceneSerializationContext& context) const override
    {
        if (context.Purpose == SceneRecordPurpose::Authoring && !Authorable())
            return true;
        const EntitiesInScope reading(context, &world, context.Unresolved);
        if constexpr (std::is_empty_v<Component>)
        {
            // A tag's presence is its whole value: it has no column, so
            // TryGet answers null even when the signature bit is set.
            if (!world.IsRegistered<Component>()
                || !world.HasComponent<Component>(entity))
                return true;
            const Component tag{};
            return SceneComponentSerialization::SaveFields(archive, tag, context, &world);
        }
        else
        {
            const Component* component =
                world.IsRegistered<Component>()
                    ? world.TryGet<Component>(entity)
                    : nullptr;
            if (!component)
                return true;

            return SceneComponentSerialization::SaveFields(archive, *component, context, &world);
        }
    }

    bool Load(IReadArchive& archive,
              EntityId entity,
              Registry& registry,
              SceneSerializationContext& context) override
    {
        return LoadIntoWorld(
            archive,
            entity,
            registry.Components,
            context);
    }

    bool LoadIntoWorld(IReadArchive& archive,
                       EntityId entity,
                       World& world,
                       SceneSerializationContext& context) override
    {
        Component component{};
        std::vector<UnresolvedEntityReference> unresolved;
        bool read = false;
        {
            const EntitiesInScope reading(context, &world, &unresolved);
            read = SceneComponentSerialization::LoadFields(archive, component, context, &world);
        }
        if (!read)
        {
            // A partial load still acquired whatever it got through.
            SceneComponentSerialization::ReleaseFields(component, context);
            return false;
        }

        const bool added = world.HasComponent<Component>(entity)
            ? WriteLoadedRow(world, entity, component, context.Rows)
            : Traits::Add(world, entity, component);

        // Either the entity's copy now owns its own reference, taken by OnAdd,
        // or nothing was added and nothing owns one. The load's reference is
        // spent either way.
        SceneComponentSerialization::ReleaseFields(component, context);
        if (added && !unresolved.empty())
            SceneComponentSerialization::AwaitEntityReferences(world, entity, TypeId(), &component, unresolved);
        return added;
    }

    bool Remove(EntityId entity, Registry& registry) const override
    {
        if (!registry.Components.IsRegistered<Component>()
            || !registry.Components.HasComponent<Component>(entity))
        {
            return true;
        }
        registry.Components.RemoveComponent<Component>(entity);
        return true;
    }
};

// The generated serializer of a component that is still state at its defaults: it has no default
// record, so a capture writes one an entity gained whole (docs/gameplay/saves.md, "The entity patch").
template <typename Component>
class ComponentSerializerWithoutDefault final : public ComponentSerializer<Component>
{
public:
    bool SaveDefault(IWriteArchive&) const override { return false; }
};
