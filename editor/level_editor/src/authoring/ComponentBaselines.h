#pragma once

#include "document/AssetFieldIo.h"

#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

class AssetSystem;
class WorldDocument;
struct ICommand;
struct IComponentSerializer;
struct RuntimeField;

// A component as an entity's source has it: a placed prefab's, or the prefab this one extends.
struct ComponentBaseline
{
    // Empty when the source has no such component, or it holds nothing. An asset field's bytes mean nothing here.
    std::vector<std::byte> Bytes;
    // What each asset field names, by the field's offset.
    std::unordered_map<std::size_t, AssetFieldValue> Assets;
};

// Compares the entities being looked at with their sources, and puts what differs back.
class ComponentBaselines
{
public:
    explicit ComponentBaselines(WorldDocument& world) : World(world) {}

    // Reading one builds it, so each is kept until other entities are looked at.
    void LookAt(std::span<const EntityId> entities);
    [[nodiscard]] const ComponentBaseline& Of(EntityId entity, IComponentSerializer& serializer);

    [[nodiscard]] bool Has(EntityId entity, const IComponentSerializer& serializer) const;
    // Brush geometry cannot be compared: each document numbers its own.
    [[nodiscard]] static bool Compares(const IComponentSerializer& serializer);
    // Whether one field, or the component as a scene file would state it, is other than the source has it.
    [[nodiscard]] bool Differs(EntityId entity, IComponentSerializer& serializer, const RuntimeField& field);
    [[nodiscard]] bool Differs(EntityId entity, IComponentSerializer& serializer);
    // What makes it as the source has it; null when it is already.
    [[nodiscard]] std::unique_ptr<ICommand> Reset(EntityId entity, IComponentSerializer& serializer,
                                                  const RuntimeField& field);
    [[nodiscard]] std::unique_ptr<ICommand> Reset(EntityId entity, IComponentSerializer& serializer);

    // The components the source has and the entity no longer does.
    [[nodiscard]] std::vector<IComponentSerializer*> RemovedFrom(EntityId entity) const;
    // Null when the source has no such component or the entity has it still.
    [[nodiscard]] std::unique_ptr<ICommand> Restore(EntityId entity, IComponentSerializer& serializer) const;

private:
    struct Kept
    {
        EntityId Entity;
        const IComponentSerializer* Serializer = nullptr;
        ComponentBaseline Baseline;
        // Whether the whole component differed, at one revision of the document: telling writes it out.
        std::optional<std::pair<std::uint64_t, bool>> Differed;
    };

    [[nodiscard]] Kept& KeptOf(EntityId entity, IComponentSerializer& serializer);

    [[nodiscard]] std::optional<JsonValue> ValuesOf(EntityId entity, const IComponentSerializer& serializer) const;
    [[nodiscard]] const std::byte* LiveBytes(EntityId entity, const IComponentSerializer& serializer) const;

    WorldDocument& World;
    std::vector<EntityId> LookedAt;
    // Stable addresses: references into it are handed out.
    std::deque<Kept> Baselines;
};
