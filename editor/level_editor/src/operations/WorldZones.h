#pragma once

#include "operations/EditorOperations.h"

#include <core/metadata/DataSchema.h>

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class EditorDocument;
class WorldDocument;
struct WorldPartitionManifest;

// A zone named by its id, or failing that by the name it shows.
[[nodiscard]] std::optional<ZoneId> ZoneNamed(const WorldPartitionManifest& manifest, std::string_view text);

// {id, name}, the name as the world shows it.
[[nodiscard]] JsonValue ZoneJson(const WorldPartitionManifest& manifest, ZoneId zone);
[[nodiscard]] DataFieldSchema ZoneSchema(std::string key);

// An opening an operation names, in whichever open zone holds it.
struct ZoneOpening
{
    ZoneId Zone;
    EditorDocument* Document = nullptr;
    EntityId Entity;
    // Origin mid-sill, +Y up, +Z out of the opening's space.
    Transform3f Frame;
    float Width = 0.0f;
    float Height = 0.0f;
};

// The opening `subject` names in the first open zone, in manifest order, where
// it names one; refused when no open zone does.
[[nodiscard]] std::optional<ZoneOpening> OpeningInOpenZones(WorldDocument& world, std::string_view subject,
                                                            EditorOperationOutcome& refusal);

// world.focus: which document of a world the level operations read and write,
// a zone or the world scene that holds the docks. `world` must outlive their
// registration.
[[nodiscard]] std::vector<EditorOperationEntry> WorldFocusOperations(WorldDocument& world);
