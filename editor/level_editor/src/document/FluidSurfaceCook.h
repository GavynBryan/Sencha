#pragma once

#include "brush/BrushEvaluation.h"

#include <assets/cook/BrushGeometryCook.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>

#include <span>
#include <string>
#include <vector>

class EditorScene;
struct AssetRef;
struct DocumentCookContext;
struct FluidSurface;

// Whether `entity` is a shown brush that holds fluid.
[[nodiscard]] bool IsFluidBrush(const EditorScene& scene, EntityId entity);

// The faces drawn as a fluid volume's surface: its brush's level top, in the
// entity's own frame, with the materials painted on it. Empty, with `reason`,
// when the brush has no level top or its entity already draws a mesh.
[[nodiscard]] std::vector<CookFace> CookFluidSurfaceFaces(const EditorScene& scene, EntityId volume,
                                                          const BrushEvaluationPolicy& policy,
                                                          const AssetRef& levelDefault, std::string& reason);

// Gives each surface's entity in `scene` a mesh of its own. It is no part of the
// level's cells, so the light bakes neither trace it nor chart it. Returns false
// with the context result carrying the error.
[[nodiscard]] bool EmitFluidSurfaces(const DocumentCookContext& ctx, std::span<const FluidSurface> surfaces,
                                     JsonValue& scene);
