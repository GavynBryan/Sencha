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

// Stages the cooked scene of one cook, with the meshes of its fluid surfaces and of the
// decals cut from `meshes`. The .smap names its dependencies and its sidecars.
// Takes the snapshot's passthrough scene, and appends the cook's cell and lightmap
// entities (`cellEntities`) to it before compiling it. Owns the CookedScene progress
// step. Returns false with the context result carrying the error or cancellation;
// nothing is committed here.
[[nodiscard]] bool WriteCookedSceneArtifacts(
    const DocumentCookContext& ctx,
    DocumentCookSnapshot& snapshot,
    const std::vector<CellMesh>& meshes,
    JsonValue::Array& cellEntities,
    const SmapSidecars& sidecars);
