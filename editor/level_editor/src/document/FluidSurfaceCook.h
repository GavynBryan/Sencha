#pragma once

#include "brush/BrushEvaluation.h"

#include <assets/cook/BrushGeometryCook.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <string>
#include <vector>

class EditorScene;
struct AssetRef;
struct DocumentCookContext;
struct FluidSurfaceCookInput;

// Whether `entity` is a shown brush that holds fluid.
[[nodiscard]] bool IsFluidBrush(const EditorScene& scene, EntityId entity);

// What is drawn as a fluid volume's surface, before it is cut.
struct FluidSurface
{
    // Its brush's level top, in the entity's own frame, with the materials painted on
    // it. Empty, with `Refusal` saying why, where the volume cannot draw a surface.
    std::vector<CookFace> Faces{};
    std::string Refusal{};
    Transform3f ToWorld = Transform3f::Identity();
    Vec3d Up = Vec3d::Up();
    // Metres across the cells it is to be cut into, 0 to leave it whole.
    float Cell = 0.0f;
};

[[nodiscard]] FluidSurface FluidSurfaceOf(const EditorScene& scene, EntityId volume,
                                          const BrushEvaluationPolicy& policy, const AssetRef& levelDefault);

// The triangles drawn: the surface's faces, cut into its cells.
[[nodiscard]] std::vector<CookFace> CutFluidSurface(const FluidSurface& surface);

// What the surface may cover with waves on it, in the entity's own frame.
[[nodiscard]] Aabb3d BoundsWithWaves(const FluidSurface& surface);

// Gives each surface's entity in `scene` a mesh of its own. It is no part of the
// level's cells, so the light bakes neither trace it nor chart it. Returns false
// with the context result carrying the error.
[[nodiscard]] bool EmitFluidSurfaces(const DocumentCookContext& ctx, std::span<const FluidSurfaceCookInput> surfaces,
                                     JsonValue& scene);
