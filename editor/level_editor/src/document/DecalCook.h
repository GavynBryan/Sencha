#pragma once

#include "CellArtifactCook.h"

#include <core/json/JsonValue.h>

#include <span>

struct DecalCookInput;
struct DocumentCookContext;
struct DocumentCookResult;

// Cuts the level's decals out of its cells and placed meshes and adds the entities that draw them to `scene`:
// one for each surface and order, more past a mesh's sections. No bake sees them. Returns false with the
// context result carrying the error.
[[nodiscard]] bool EmitDecals(const DocumentCookContext& ctx, const DecalCookInput& decals,
                              std::span<const PendingCellMesh> cells, JsonValue& scene);

// Warns of decals that lie on nothing, and of orders split over several meshes. EmitDecals calls it; a cook that
// reuses what an earlier one cut calls it alone.
void ReportDecals(const DecalCookInput& decals, DocumentCookResult& result);
