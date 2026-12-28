#include "authoring/ComponentBaselines.h"

#include "document/DocumentSerialization.h"
#include "document/WorldDocument.h"
#include "document/commands/AssetFieldEditCommand.h"
#include "document/commands/RawComponentAddCommand.h"
#include "document/commands/RawComponentEditCommand.h"
#include "document/commands/ValueCommand.h"
#include "scene_source/Json5Convert.h"

#include <assets/runtime/AssetSystem.h>
#include <core/json/JsonEquals.h>
#include <core/metadata/RuntimeSchema.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace
{
std::size_t SpanOf(const RuntimeField& field)
{
    return field.Size * field.Count;
}

bool SameAssets(const AssetFieldValue& a, const AssetFieldValue& b)
{
    return std::ranges::equal(a.Refs, b.Refs, [](const AssetRef& one, const AssetRef& other) {
        return SameAsset(one, other) || (!one.IsValid() && !other.IsValid());
    });
}

PersistentEntityId TargetOf(const RuntimeField& field, const std::byte* component)
{
    PersistableRef reference;
    std::memcpy(&reference, component + field.Offset, sizeof(reference));
    return reference.Target;
}
} // namespace

void ComponentBaselines::LookAt(std::span<const EntityId> entities)
{
    if (std::ranges::equal(LookedAt, entities))
        return;
    LookedAt.assign(entities.begin(), entities.end());
    Baselines.clear();
}

const ComponentBaseline& ComponentBaselines::Of(EntityId entity, IComponentSerializer& serializer)
{
    return KeptOf(entity, serializer).Baseline;
}

ComponentBaselines::Kept& ComponentBaselines::KeptOf(EntityId entity, IComponentSerializer& serializer)
{
    const std::pair key{ entity, static_cast<const IComponentSerializer*>(&serializer) };
    if (const auto kept = Baselines.find(key); kept != Baselines.end())
        return kept->second;
    EditorDocument& document = World.FocusDocument();
    AssetSystem* assets = document.GetAssetSystem();
    ComponentBaseline read;
    (void)document.ReadBaselineComponent(entity, serializer, [&](std::span<const std::byte> bytes) {
        read.Bytes.assign(bytes.begin(), bytes.end());
        for (const RuntimeField& field : serializer.RuntimeFields())
            if (field.Asset != AssetType::Unknown)
                read.Assets.emplace(field.Offset, assets != nullptr
                                                      ? ReadAssetField(*assets, field.Asset, field.Arity,
                                                                       bytes.data() + field.Offset)
                                                      : AssetFieldValue{});
    });
    return Baselines.emplace(key, Kept{ std::move(read), std::nullopt }).first->second;
}

std::optional<JsonValue> ComponentBaselines::ValuesOf(EntityId entity, const IComponentSerializer& serializer) const
{
    const Json5Value* baseline = World.FocusDocument().ProjectionBaselineOf(entity);
    const Json5Value* values = baseline != nullptr ? baseline->Find(serializer.JsonKey()) : nullptr;
    return values != nullptr ? std::optional(Json5ToJson(*values)) : std::nullopt;
}

const std::byte* ComponentBaselines::LiveBytes(EntityId entity, const IComponentSerializer& serializer) const
{
    const ::World& world = std::as_const(World.FocusDocument().GetScene().GetRegistry()).Components;
    const ComponentId id = world.GetComponentIdByType(serializer.TypeId());
    return id != InvalidComponentId ? static_cast<const std::byte*>(world.GetComponentRaw(entity, id)) : nullptr;
}

bool ComponentBaselines::Has(EntityId entity, const IComponentSerializer& serializer) const
{
    const Json5Value* baseline = World.FocusDocument().ProjectionBaselineOf(entity);
    return baseline != nullptr && baseline->Find(serializer.JsonKey()) != nullptr;
}

bool ComponentBaselines::Differs(EntityId entity, IComponentSerializer& serializer, const RuntimeField& field)
{
    const std::byte* live = LiveBytes(entity, serializer);
    const ComponentBaseline& baseline = Of(entity, serializer);
    if (live == nullptr || field.ReadOnly || field.Offset + SpanOf(field) > baseline.Bytes.size())
        return false;
    if (field.Asset != AssetType::Unknown)
    {
        AssetSystem* assets = World.FocusDocument().GetAssetSystem();
        return assets != nullptr
            && !SameAssets(ReadAssetField(*assets, field.Asset, field.Arity, live + field.Offset),
                           baseline.Assets.at(field.Offset));
    }
    // The live handle beside the identity is this session's own.
    if (field.EntityReference)
        return TargetOf(field, live) != TargetOf(field, baseline.Bytes.data());
    return std::memcmp(live + field.Offset, baseline.Bytes.data() + field.Offset, SpanOf(field)) != 0;
}

bool ComponentBaselines::Compares(const IComponentSerializer& serializer)
{
    return !IsDocumentLocalComponent(serializer.JsonKey())
        && serializer.TypeId() != ResolveComponentTypeId<PersistentIdComponent>();
}

bool ComponentBaselines::Differs(EntityId entity, IComponentSerializer& serializer)
{
    const EditorDocument& document = World.FocusDocument();
    if (!Has(entity, serializer) || !serializer.HasComponent(entity, document.GetScene().GetRegistry()))
        return false;
    Kept& kept = KeptOf(entity, serializer);
    if (!kept.Differed.has_value() || kept.Differed->first != document.Revision())
        kept.Differed.emplace(document.Revision(), !JsonEquals(document.CaptureComponent(entity, serializer),
                                                               *ValuesOf(entity, serializer)));
    return kept.Differed->second;
}

std::unique_ptr<ICommand> ComponentBaselines::Reset(EntityId entity, IComponentSerializer& serializer,
                                                    const RuntimeField& field)
{
    if (!Differs(entity, serializer, field))
        return nullptr;
    EditorDocument& document = World.FocusDocument();
    EditorScene& scene = document.GetScene();
    const ComponentId id = scene.GetRegistry().Components.GetComponentIdByType(serializer.TypeId());
    const std::byte* live = LiveBytes(entity, serializer);
    const ComponentBaseline& baseline = Of(entity, serializer);
    if (field.Asset != AssetType::Unknown)
    {
        AssetSystem& assets = *document.GetAssetSystem();
        return std::make_unique<AssetFieldEditCommand>(
            entity, id, field.Offset, field.Asset, field.Arity,
            ReadAssetField(assets, field.Asset, field.Arity, live + field.Offset), baseline.Assets.at(field.Offset), scene,
            document, assets);
    }
    std::vector<std::byte> before(live, live + baseline.Bytes.size());
    std::vector<std::byte> after = before;
    std::memcpy(after.data() + field.Offset, baseline.Bytes.data() + field.Offset, SpanOf(field));
    return std::make_unique<RawComponentEditCommand>(entity, id, std::move(before), std::move(after), scene, document);
}

std::unique_ptr<ICommand> ComponentBaselines::Reset(EntityId entity, IComponentSerializer& serializer)
{
    if (!Differs(entity, serializer))
        return nullptr;
    EditorDocument& document = World.FocusDocument();
    return MakeEntityValueCommand(
        entity, document.CaptureComponent(entity, serializer), *ValuesOf(entity, serializer),
        [&document, &serializer](EditorScene&, EntityId live, const JsonValue& values) {
            (void)document.RestoreComponent(live, serializer, values);
        },
        document);
}

std::vector<IComponentSerializer*> ComponentBaselines::RemovedFrom(EntityId entity) const
{
    EditorDocument& document = World.FocusDocument();
    std::vector<IComponentSerializer*> removed;
    if (const Json5Value* baseline = document.ProjectionBaselineOf(entity))
        for (const Json5Value::Member& member : baseline->Members)
            if (IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey(member.first);
                serializer != nullptr && serializer->IsRemovable()
                && !serializer->HasComponent(entity, document.GetScene().GetRegistry()))
                removed.push_back(serializer);
    return removed;
}

std::unique_ptr<ICommand> ComponentBaselines::Restore(EntityId entity, IComponentSerializer& serializer) const
{
    EditorDocument& document = World.FocusDocument();
    Registry& registry = document.GetScene().GetRegistry();
    const ComponentId id = registry.Components.GetComponentIdByType(serializer.TypeId());
    std::optional<JsonValue> values = ValuesOf(entity, serializer);
    if (!values.has_value() || id == InvalidComponentId || serializer.HasComponent(entity, registry))
        return nullptr;
    return std::make_unique<RawComponentAddCommand>(entity, id, serializer, std::move(*values), document.GetScene(),
                                                    document);
}
