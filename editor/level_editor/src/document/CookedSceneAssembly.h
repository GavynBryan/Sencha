#pragma once

#include "CellArtifactCook.h"
#include "DocumentCook.h"
#include "DocumentCookPaths.h"

#include <core/json/JsonValue.h>
#include <world/scene/SmapFormat.h>

#include <filesystem>
#include <vector>

struct DocumentCookContext;
struct DocumentCookSnapshot;

// Writes the geometry and scene artifacts of one cook into staging: the staged
// cell meshes, the meshes of the fluid surfaces and of the decals, the AssetId map, and the
// assembled .smap, which names its dependencies and its sidecars.
// Takes the snapshot's passthrough scene, and appends the cook's cell and lightmap
// entities (`cellEntities`) to it before compiling it. Owns the CookedScene progress
// step. Returns false with the context result carrying the error or cancellation;
// nothing is committed here.
[[nodiscard]] bool WriteCookedSceneArtifacts(
    const DocumentCookContext& ctx,
    DocumentCookSnapshot& snapshot,
    const std::vector<PendingCellMesh>& meshes,
    JsonValue::Array& cellEntities,
    const SmapSidecars& sidecars);
