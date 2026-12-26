#pragma once

#include <core/identity/Id.h>
#include <core/metadata/DataSchema.h>
#include <core/metadata/EntityReferenceField.h>
#include <ecs/EntityId.h>
#include <world/serialization/SceneFieldCodec.h>

#include <cstdint>
#include <string>

class World;

struct PersistableRef
{
    EntityId Entity;
    PersistentEntityId Target;

    friend bool operator==(const PersistableRef&, const PersistableRef&) = default;
};

// Mints the entity an identity on the authority when it has none.
[[nodiscard]] PersistableRef MakePersistableRef(World& world, EntityId entity);
// Never mints: an entity without an identity gives a reference no save can follow.
[[nodiscard]] PersistableRef PersistableRefOf(const World& world, EntityId entity);
[[nodiscard]] EntityId ResolvePersistableRef(const World& world, const PersistableRef& ref);
void RefreshPersistableRef(const World& world, PersistableRef& ref);

enum class EntityPresence : std::uint8_t
{
    // The reference names nothing.
    None,
    Here,
    // Not in the world now, and nothing says it ended: its zone is not loaded.
    Away,
    Ended,
};

struct FoundEntity
{
    EntityPresence Presence = EntityPresence::None;
    // Set only while Here.
    EntityId Entity{};
};

[[nodiscard]] FoundEntity FindEntity(const World& world, PersistentEntityId id);
// An entity that has no identity and is not alive has ended.
[[nodiscard]] FoundEntity FindEntity(const World& world, const PersistableRef& ref);

// What a log calls an entity: its persistent id where it has one, which a person can find again in a scene or save.
[[nodiscard]] std::string EntityNameForLog(const World& world, EntityId entity);

template <>
inline constexpr bool NamesEntity<PersistableRef> = true;

template <>
struct SceneFieldCodec<PersistableRef>
{
    // A placement renames the reference when it names one of its own members.
    static constexpr DataFieldKind CompositionKind = DataFieldKind::Entity;
    static bool Save(IWriteArchive&, std::string_view, const PersistableRef&, SceneSerializationContext&);
    static bool Load(IReadArchive&, std::string_view, PersistableRef&, SceneSerializationContext&);
};
