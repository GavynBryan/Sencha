#pragma once

#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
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
    DecalBox Box;
    std::int32_t Order = 0;
    // The one mesh it lies on, by its place in DecalCookInput::Meshes. Without one it lies on all that stands still.
    std::optional<std::size_t> OnlyOnMesh;
};

// A placed mesh a decal may lie on.
struct DecalMesh
{
    std::uint32_t SceneEntityIndex = UINT32_MAX;
    Transform3f ToWorld = Transform3f::Identity();
    std::shared_ptr<const MeshGeometry> Geometry;
    std::uint32_t Sections = 0; // that take decals, one bit each
    bool StandsStill = true;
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
