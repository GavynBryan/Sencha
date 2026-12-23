#pragma once

#include "DocumentCook.h"

#include <assets/cook/BrushClustering.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <math/Vec.h>
#include <assets/static_mesh/MeshGeometry.h>

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct DocumentCookContext;

// The components StaticMeshEntityAt gives an entity, by scene key.
[[nodiscard]] std::span<const std::string_view> CellEntityComponentKeys();

// An entity of the cooked scene that draws `staticMesh` at `position`, unturned and unscaled.
[[nodiscard]] JsonValue StaticMeshEntityAt(const Vec3d& position, JsonValue::Object staticMesh);

// A cell mesh staged but not yet written: the lighting bake needs every cell's
// geometry (for the shared occlusion BVH) before any cell mesh is finalized on
// disk, so the writer holds the geometry until the bake completes. Origin is the
// cell's world translation.
struct PendingCellMesh
{
    std::filesystem::path Physical;
    MeshGeometry          Geometry;
    std::vector<AssetRef> Materials; // by section slot
    Vec3d                 Origin;
};

// Bakes each clustered cell into a render mesh (staged, held in `meshes`) and
// its scene StaticMesh entity (`entities`). Records mesh and material
// membership in the context's catalog and mesh asset paths on its result. Owns
// the RenderMeshes progress step and the per-cell cancellation check. Returns
// false with the context result carrying the error or cancellation.
[[nodiscard]] bool EmitCellArtifacts(
    const DocumentCookContext& ctx,
    const std::vector<BrushCell>& cells,
    std::vector<PendingCellMesh>& meshes,
    JsonValue::Array& entities);
