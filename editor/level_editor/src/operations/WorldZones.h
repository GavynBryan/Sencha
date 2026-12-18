#pragma once

#include "document/LinkAuthoring.h"
#include "operations/EditorOperations.h"

#include <core/metadata/DataSchema.h>

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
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

// A brush face an operation names, in whichever open zone holds the brush.
struct ZoneFace
{
    ZoneId Zone;
    EditorDocument* Document = nullptr;
    EntityId Entity;
    std::uint32_t Face = 0;
    LinkFace Shape;
};

// The face toward the axis direction `facing` (FaceToward) of the brush
// `subject` names in the first open zone, in manifest order, that holds it.
// `levelFaceTop` is LinkFaceOf's. Refused when no open zone holds the brush
// (subject.not_found) or it has no face that way (brush.no_face).
[[nodiscard]] std::optional<ZoneFace> FaceInOpenZones(WorldDocument& world, std::string_view subject,
                                                      std::string_view facing,
                                                      const std::optional<Vec3d>& levelFaceTop,
                                                      EditorOperationOutcome& refusal);

// world.focus: which document of a world the level operations read and write,
// a zone or the world scene that holds the docks. `world` must outlive their
// registration.
[[nodiscard]] std::vector<EditorOperationEntry> WorldFocusOperations(WorldDocument& world);
