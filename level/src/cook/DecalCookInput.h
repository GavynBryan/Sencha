#pragma once

#include "document/DecalPlacement.h"
#include "DecalReceiver.h"

#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

class CookSourceFiles;
class EditorDocument;
struct CookBrushGeometry;
struct CookDiagnostic;
struct PlacedMesh;
struct RuntimeAssets;

// A decal of the level that has a picture to lay and a box to lay it in.
struct PlacedDecal
{
    std::string Label;
    AssetRef Material;
    DecalPlacement Placement;
};

// A placed mesh a decal may lie on.
struct DecalMesh
{
    std::uint32_t SceneEntityIndex = UINT32_MAX;
    std::shared_ptr<const MeshGeometry> Geometry;
    DecalReceiver Receiver;
};

struct DecalCookInput
{
    std::vector<PlacedDecal> Decals; // in document order
    std::vector<DecalMesh> Meshes;
    std::set<std::string, std::less<>> BrushMaterialsThatTakeNoDecals; // paths
};

[[nodiscard]] bool HasDecalsToCook(const EditorDocument& document);

// Every visible decal of the level and what it may lie on; empty for a level without one, and when `assets` is
// null, for a material's handle cannot then be turned into its path. `brushes` is what the cells are made of,
// and `sceneIndices` says where in the cooked scene an entity is. `diagnostics` names each decal left out.
[[nodiscard]] DecalCookInput CollectDecals(const EditorDocument& document, const RuntimeAssets* assets,
                                           CookSourceFiles& files, std::span<const PlacedMesh> placed,
                                           const std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
                                           std::span<const CookBrushGeometry> brushes,
                                           std::vector<CookDiagnostic>& diagnostics);
