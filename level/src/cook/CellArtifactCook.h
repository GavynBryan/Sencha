#pragma once

#include "DocumentCook.h"

#include <assets/cook/BrushClustering.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <math/Vec.h>
#include <assets/static_mesh/MeshGeometry.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct DocumentCookContext;

// The components StaticMeshEntityAt gives an entity, by scene key.
[[nodiscard]] std::span<const std::string_view> CellEntityComponentKeys();

// An entity of the cooked scene that draws `staticMesh` at `position`, unturned and unscaled.
[[nodiscard]] JsonValue StaticMeshEntityAt(const Vec3d& position, JsonValue::Object staticMesh);

// A cell's render mesh, which the lighting bakes trace against and decals are cut from.
// Origin is the cell's world translation.
struct CellMesh
{
    MeshGeometry          Geometry;
    std::vector<AssetRef> Materials; // by section slot
    Vec3d                 Origin;
};

// Bakes each clustered cell into a render mesh (staged, and held in `meshes`) and
// its scene StaticMesh entity (`entities`). Records mesh and material
// membership in the context's catalog and mesh asset paths on its result. Owns
// the RenderMeshes progress step and the per-cell cancellation check. Returns
// false with the context result carrying the error or cancellation.
[[nodiscard]] bool EmitCellArtifacts(
    const DocumentCookContext& ctx,
    const std::vector<BrushCell>& cells,
    std::vector<CellMesh>& meshes,
    JsonValue::Array& entities);
