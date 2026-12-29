#include <attach/LeasedMesh.h>

#include <core/assets/AssetRef.h>
#include <core/assets/AssetStoreTable.h>
#include <ecs/World.h>

#include <algorithm>
#include <cstdint>
#include <vector>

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
    out.Material.clear();
    std::vector<std::uint64_t> members;
    for (const AssetRef& material : materials)
    {
        out.Material.push_back(single->TryAcquireLease(material.Path));
        members.push_back(out.Material.back().OpaqueToken());
    }
    if (!out.Mesh.IsValid()
        || std::ranges::any_of(out.Material, [](const AssetLease& lease) { return !lease.IsValid(); }))
        return LeasedMeshResult::Missing;
    out.Materials = sets->InternList(members);
    return LeasedMeshResult::Leased;
}
