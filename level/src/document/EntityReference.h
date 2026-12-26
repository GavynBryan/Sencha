#pragma once

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class EditorDocument;
class WorldDocument;

struct LoadedDocument
{
    const EditorDocument* Document = nullptr;
    ZoneId Zone;
    bool WorldScene = false;
};

// Manifest order, then the world scene: the order a reference is looked for in.
[[nodiscard]] std::vector<LoadedDocument> LoadedDocuments(WorldDocument& world);
// Empty for a document that is a level of its own.
[[nodiscard]] std::string DocumentPlace(const WorldDocument& world, const LoadedDocument& document);

enum class EntityReferenceState : std::uint8_t
{
    None,
    Loaded,
    NotLoaded, // expected in a zone that is not loaded
    Unlocated, // in no loaded document while some zone is not loaded
    Missing,   // in no document, every one of them loaded
    Malformed,
};

struct EntityReferenceReading
{
    EntityReferenceState State = EntityReferenceState::None;
    PersistentEntityId Target;
    const EditorDocument* Document = nullptr;
    EntityId Entity;
    bool InWorldScene = false;
    ZoneId Zone;
    std::string Text;
};

// `expected` is the zone the holder records for its target, if it records one.
[[nodiscard]] EntityReferenceReading ReadEntityReference(WorldDocument& world, std::string_view value,
                                                         ZoneId expected = {});
