#pragma once

#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/StaticMeshComponent.h>

#include <memory>
#include <vector>

class CookSourceFiles;
class EditorDocument;
struct RuntimeAssets;

// A mesh an entity places, as the cook reads it.
struct PlacedMesh
{
    EntityId Entity;
    StaticMeshComponent Component;
    Transform3f ToWorld = Transform3f::Identity();
    std::shared_ptr<const MeshGeometry> Geometry;
    std::vector<AssetRef> SlotMaterials;
};

// In entity order. The geometry is read from disk, since the runtime caches hold none on the CPU.
// None when `assets` is null: a mesh's handle cannot then be turned into its path.
[[nodiscard]] std::vector<PlacedMesh> CollectPlacedMeshes(const EditorDocument& document, const RuntimeAssets* assets,
                                                          CookSourceFiles& files);
