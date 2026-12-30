#pragma once

#include <core/assets/AssetLease.h>
#include <render/MaterialSetHandle.h>
#include <render/skinned_mesh/SkinnedMeshHandle.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstdint>
#include <span>
#include <vector>

class World;
struct AssetRef;

enum class LeasedMeshResult : std::uint8_t
{
    Leased,
    // This World has no mesh or material stores: it draws nothing.
    Unavailable,
    // The mesh or a material is not there.
    Missing,
};

// A mesh, static or skinned as its reference says, and the materials it draws with
// in slot order, leased for as long as this lives. A mesh component given its
// handles takes references of its own.
struct LeasedMesh
{
    AssetLease Mesh;
    std::vector<AssetLease> Material;
    AssetLease Materials;

    [[nodiscard]] StaticMeshHandle MeshHandle() const { return StaticMeshHandle::FromToken(Mesh.OpaqueToken()); }
    [[nodiscard]] SkinnedMeshHandle SkinnedHandle() const { return SkinnedMeshHandle::FromToken(Mesh.OpaqueToken()); }
    [[nodiscard]] MaterialSetHandle MaterialsHandle() const
    {
        return MaterialSetHandle::FromToken(Materials.OpaqueToken());
    }
};

// Leases each material in order, resident or not; false when one is not resident or this World has no materials.
bool LeaseMaterials(const World& world, std::span<const AssetRef> materials, std::vector<AssetLease>& out);

// Takes only what is already resident: a mesh or a material still loading is Missing.
LeasedMeshResult LeaseMesh(const World& world, const AssetRef& mesh, std::span<const AssetRef> materials,
                           LeasedMesh& out);
