#pragma once

#include <assets/cook/BrushGeometryCook.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct DocumentCookContext;

// A render mesh a cook made, and the materials of its sections by slot.
struct RenderMesh
{
    MeshGeometry          Geometry;
    std::vector<AssetRef> Materials;
};

// The mesh `faces` bake into. Null with the context result carrying the error.
[[nodiscard]] std::optional<RenderMesh> BakeRenderMesh(const DocumentCookContext& ctx, std::span<const CookFace> faces);

// Stages `mesh` as the mesh `name` of this document, records its materials in the context's
// catalog, and returns the StaticMesh component that draws it. Null with the context result
// carrying the error.
[[nodiscard]] std::optional<JsonValue::Object> StageRenderMesh(const DocumentCookContext& ctx, const RenderMesh& mesh,
                                                               std::string_view name);
