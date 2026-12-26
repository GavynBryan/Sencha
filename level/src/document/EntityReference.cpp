#include "EntityReference.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityLabel.h"
#include "document/WorldDocument.h"

#include <algorithm>
#include <format>
#include <optional>

namespace
{
std::string Placed(std::string name, const std::string& place)
{
    return place.empty() ? name : std::format("{} \xC2\xB7 {}", name, place);
}
} // namespace

std::vector<LoadedDocument> LoadedDocuments(WorldDocument& world)
{
    std::vector<LoadedDocument> loaded;
    world.VisitOpenZones([&](ZoneId zone, EditorDocument& document, const ZoneViewState&) {
        loaded.push_back({ .Document = &document, .Zone = zone, .WorldScene = false });
    });
    if (world.IsWorld())
        loaded.push_back({ .Document = &world.WorldSceneDocument(), .Zone = {}, .WorldScene = true });
    return loaded;
}

std::string DocumentPlace(const WorldDocument& world, const LoadedDocument& document)
{
    if (document.WorldScene)
        return "World scene";
    if (!world.IsWorld() || !document.Zone.IsValid())
        return {};
    return ZoneDisplayName(world.Manifest(), document.Zone);
}

EntityReferenceReading ReadEntityReference(WorldDocument& world, std::string_view value, ZoneId expected)
{
    EntityReferenceReading reading;
    if (value.empty())
    {
        reading.Text = "None";
        return reading;
    }
    const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
    if (!target.has_value())
    {
        reading.State = EntityReferenceState::Malformed;
        reading.Text = std::format("Not an identity: {}", value);
        return reading;
    }
    reading.Target = *target;
    for (const LoadedDocument& document : LoadedDocuments(world))
    {
        const EntityId entity = document.Document->GetScene().EntityWithPersistentId(*target);
        if (!entity.IsValid())
            continue;
        reading.State = EntityReferenceState::Loaded;
        reading.Document = document.Document;
        reading.Entity = entity;
        reading.InWorldScene = document.WorldScene;
        reading.Zone = document.Zone;
        reading.Text = Placed(EntityLabel(*document.Document, entity), DocumentPlace(world, document));
        return reading;
    }
    const std::string id = PersistentEntityIdToString(*target);
    if (world.IsWorld() && expected.IsValid() && !world.IsZoneOpen(expected))
    {
        reading.State = EntityReferenceState::NotLoaded;
        reading.Zone = expected;
        reading.Text = std::format("In {}, not loaded", ZoneDisplayName(world.Manifest(), expected));
        return reading;
    }
    const bool someZoneClosed = std::ranges::any_of(world.Manifest().Zones, [&](const ZoneHeader& zone) {
        return !world.IsZoneOpen(zone.Id);
    });
    reading.State = someZoneClosed ? EntityReferenceState::Unlocated : EntityReferenceState::Missing;
    reading.Text = someZoneClosed ? std::format("Not in a loaded zone \xC2\xB7 {}", id)
                                  : std::format("Missing \xC2\xB7 {}", id);
    return reading;
}
