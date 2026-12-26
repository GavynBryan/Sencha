#pragma once

#include <core/assets/AssetLease.h>
#include <render/MaterialSetHandle.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstdint>

class World;
struct AssetRef;

enum class LeasedMeshResult : std::uint8_t
{
    Leased,
    // This World has no mesh or material stores: it draws nothing.
    Unavailable,
    // The mesh or the material is not there.
    Missing,
};

// A static mesh and the one material it draws with, leased for as long as this
// lives. A StaticMeshComponent given its handles takes references of its own.
struct LeasedMesh
{
    AssetLease Mesh;
    AssetLease Material;
    AssetLease Materials;

    [[nodiscard]] StaticMeshHandle MeshHandle() const { return StaticMeshHandle::FromToken(Mesh.OpaqueToken()); }
    [[nodiscard]] MaterialSetHandle MaterialsHandle() const
    {
        return MaterialSetHandle::FromToken(Materials.OpaqueToken());
    }
};

LeasedMeshResult LeaseMesh(const World& world, const AssetRef& mesh, const AssetRef& material, LeasedMesh& out);
