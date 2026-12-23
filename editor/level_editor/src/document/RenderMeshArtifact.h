#pragma once

#include <assets/cook/BrushGeometryCook.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct DocumentCookContext;

// A render mesh a cook makes: its geometry, the staged file it goes to, and the
// StaticMesh component that draws it.
struct RenderMeshArtifact
{
    std::filesystem::path Staged;
    MeshGeometry          Geometry;
    std::vector<AssetRef> Materials; // by section slot
    JsonValue::Object     Component;
};

// Makes `geometry` the mesh `name` of this document and records the mesh and
// its materials in the context's catalog and result. The file is staged, not
// written.
[[nodiscard]] RenderMeshArtifact StageRenderMesh(const DocumentCookContext& ctx, MeshGeometry geometry,
                                                 std::vector<AssetRef> materials, std::string_view name);

// The same for the mesh `faces` bake into. Null with the context result carrying the error.
[[nodiscard]] std::optional<RenderMeshArtifact> StageRenderMesh(const DocumentCookContext& ctx,
                                                                std::span<const CookFace> faces,
                                                                std::string_view name);

// Writes a staged mesh. False with the context result carrying the error.
[[nodiscard]] bool WriteRenderMesh(const DocumentCookContext& ctx, const std::filesystem::path& staged,
                                   const MeshGeometry& geometry);
