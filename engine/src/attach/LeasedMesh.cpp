#include <attach/LeasedMesh.h>

#include <core/assets/AssetRef.h>
#include <core/assets/AssetStoreTable.h>
#include <ecs/World.h>

#include <array>

LeasedMeshResult LeaseMesh(const World& world, const AssetRef& mesh, const AssetRef& material, LeasedMesh& out)
{
    const AssetStoreTable* stores = world.TryGetResource<AssetStoreTable>();
    IAssetStore* meshes = stores != nullptr ? stores->Find(AssetType::StaticMesh, AssetArity::Single) : nullptr;
    IAssetStore* materials = stores != nullptr ? stores->Find(AssetType::Material, AssetArity::Single) : nullptr;
    IAssetListStore* sets = stores != nullptr ? stores->FindList(AssetType::Material) : nullptr;
    if (meshes == nullptr || materials == nullptr || sets == nullptr)
        return LeasedMeshResult::Unavailable;
    out.Mesh = meshes->TryAcquireLease(mesh.Path);
    out.Material = materials->TryAcquireLease(material.Path);
    if (!out.Mesh.IsValid() || !out.Material.IsValid())
        return LeasedMeshResult::Missing;
    const std::array<std::uint64_t, 1> members{ out.Material.OpaqueToken() };
    out.Materials = sets->InternList(members);
    return LeasedMeshResult::Leased;
}
