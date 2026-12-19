#pragma once

#include "CellArtifactCook.h"
#include "DocumentCook.h"
#include "DocumentCookPaths.h"

#include <core/json/JsonValue.h>
#include <render/PresentationSettings.h>
#include <world/scene/SmapFormat.h>

#include <filesystem>
#include <optional>
#include <vector>

struct DocumentCookContext;

// Writes the geometry and scene artifacts of one cook into staging: the staged
// cell meshes, the AssetId map, and the assembled .smap, which carries the
// dependency table and the collision.
// Appends the cook's cell and lightmap entities (`cellEntities`) into the
// passthrough scene before compiling it. Owns the CookedScene progress step.
// Returns false with the context result carrying the error or cancellation;
// nothing is committed here.
[[nodiscard]] bool WriteCookedSceneArtifacts(
    const DocumentCookContext& ctx,
    JsonValue passthroughScene,
    const std::vector<PendingCellMesh>& meshes,
    JsonValue::Array& cellEntities,
    const std::optional<SmapCollision>& collision,
    const PresentationSettingsLayer& presentation);
