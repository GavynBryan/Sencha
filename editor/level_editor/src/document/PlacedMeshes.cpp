#include "PlacedMeshes.h"

#include "CookSourceFiles.h"
#include "EditorDocument.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <world/registry/Registry.h>

#include <string>
#include <string_view>
#include <utility>

std::vector<PlacedMesh> CollectPlacedMeshes(const EditorDocument& document, const RuntimeAssets* assets,
                                            CookSourceFiles& files)
{
    const World& world = document.GetRegistry().Components;
    std::vector<PlacedMesh> placed;
    if (assets == nullptr || !world.IsRegistered<StaticMeshComponent>())
        return placed;
    for (const EntityId entity : document.GetScene().GetAllEntities())
    {
        const StaticMeshComponent* renderer = world.TryGet<StaticMeshComponent>(entity);
        const Transform3f* toWorld = document.GetScene().TryGetWorldTransform(entity);
        if (renderer == nullptr || toWorld == nullptr)
            continue;
        const std::string_view path = assets->Assets.GetPathForLease(AssetType::StaticMesh, renderer->Mesh.ToToken());
        if (path.size() <= kAssetPathPrefix.size())
            continue;
        PlacedMesh mesh{ entity, *renderer, *toWorld, files.FindMesh(path), {} };
        if (mesh.Geometry == nullptr)
            continue;
        if (const std::vector<MaterialHandle>* slots = assets->MaterialSets.Get(renderer->Materials))
            for (const MaterialHandle slot : *slots)
                mesh.SlotMaterials.push_back(AssetRef{
                    AssetType::Material,
                    std::string(assets->Assets.GetPathForLease(AssetType::Material, slot.ToToken())) });
        placed.push_back(std::move(mesh));
    }
    return placed;
}
