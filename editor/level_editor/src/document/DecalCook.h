#pragma once

#include "CellArtifactCook.h"

#include <core/json/JsonValue.h>

#include <span>

struct DecalCookInput;
struct DocumentCookContext;
struct DocumentCookResult;

// Cuts the level's decals out of its cells and placed meshes and adds each to `scene` as the entity that
// draws it: one for each surface and order. They are no part of the level's cells, so no bake sees them.
// Returns false with the context result carrying the error.
[[nodiscard]] bool EmitDecals(const DocumentCookContext& ctx, const DecalCookInput& decals,
                              std::span<const PendingCellMesh> cells, JsonValue& scene);

// Names the decals that lie on nothing, and the orders too crowded to keep, that `result` counts. For a cook
// that cut them and for one that had nothing to do.
void ReportDecals(const DecalCookInput& decals, DocumentCookResult& result);
