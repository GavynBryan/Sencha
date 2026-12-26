#include "PlacedMeshes.h"

#include "cook/CookSourceFiles.h"
#include "PlacedComponents.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>

#include <string>
#include <string_view>
#include <utility>

std::vector<PlacedMesh> CollectPlacedMeshes(const EditorDocument& document, const RuntimeAssets* assets,
                                            CookSourceFiles& files)
{
    std::vector<PlacedMesh> placed;
    if (assets == nullptr)
        return placed;
    const auto collect = [&](EntityId entity, const StaticMeshComponent& component, const Transform3f& toWorld) {
        const std::string_view path = assets->Assets.GetPathForLease(AssetType::StaticMesh, component.Mesh.ToToken());
        const bool namesAFile = path.size() > kAssetPathPrefix.size();
        const std::shared_ptr<const MeshGeometry> geometry =
            namesAFile ? files.FindMesh(assets->Registry, path) : nullptr;
        if (geometry == nullptr)
            return;
        PlacedMesh& mesh = placed.emplace_back(entity, component, toWorld, geometry);
        if (const std::vector<MaterialHandle>* slots = assets->MaterialSets.Get(component.Materials))
            for (const MaterialHandle slot : *slots)
                mesh.SlotMaterials.push_back(AssetRef{
                    AssetType::Material,
                    std::string(assets->Assets.GetPathForLease(AssetType::Material, slot.ToToken())) });
    };
    ForEachPlacedComponent<StaticMeshComponent>(document, collect);
    return placed;
}
