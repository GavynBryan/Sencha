#include <attach/LeasedMesh.h>

#include <core/assets/AssetRef.h>
#include <core/assets/AssetStoreTable.h>
#include <ecs/World.h>

#include <algorithm>
#include <cstdint>
#include <vector>

bool LeaseMaterials(const World& world, std::span<const AssetRef> materials, std::vector<AssetLease>& out)
{
    const AssetStoreTable* stores = world.TryGetResource<AssetStoreTable>();
    IAssetStore* single = stores != nullptr ? stores->Find(AssetType::Material, AssetArity::Single) : nullptr;
    out.clear();
    for (const AssetRef& material : materials)
        out.push_back(single != nullptr ? single->TryAcquireLease(material.Path) : AssetLease{});
    return single != nullptr && std::ranges::all_of(out, [](const AssetLease& lease) { return lease.IsValid(); });
}

LeasedMeshResult LeaseMesh(const World& world, const AssetRef& mesh, std::span<const AssetRef> materials,
                           LeasedMesh& out)
{
    const AssetStoreTable* stores = world.TryGetResource<AssetStoreTable>();
    IAssetStore* meshes = stores != nullptr ? stores->Find(mesh.Type, AssetArity::Single) : nullptr;
    IAssetStore* single = stores != nullptr ? stores->Find(AssetType::Material, AssetArity::Single) : nullptr;
    IAssetListStore* sets = stores != nullptr ? stores->FindList(AssetType::Material) : nullptr;
    if (meshes == nullptr || single == nullptr || sets == nullptr)
        return LeasedMeshResult::Unavailable;
    out.Mesh = meshes->TryAcquireLease(mesh.Path);
    if (!LeaseMaterials(world, materials, out.Material) || !out.Mesh.IsValid())
        return LeasedMeshResult::Missing;
    std::vector<std::uint64_t> members;
    for (const AssetLease& material : out.Material)
        members.push_back(material.OpaqueToken());
    out.Materials = sets->InternList(members);
    return LeasedMeshResult::Leased;
}
