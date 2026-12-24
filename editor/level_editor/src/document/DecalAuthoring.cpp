#include "DecalAuthoring.h"

#include "DecalCrowding.h"
#include "DecalPlacement.h"
#include "EditorDocument.h"
#include "project/MaterialLibrary.h"

#include <assets/runtime/AssetSystem.h>
#include <render/MaterialCache.h>

#include <cassert>
#include <cstring>
#include <format>

namespace
{
MaterialHandle MaterialOf(const AssetLease& lease)
{
    return MaterialHandle::FromToken(lease.OpaqueToken());
}
} // namespace

std::string WhyNotADecal(const std::string& path, const EditorDocument& document)
{
    if (path.empty())
        return "pick a decal material first";
    AssetSystem* assets = document.GetAssetSystem();
    const MaterialCache* materials = document.GetMaterials();
    if (assets == nullptr || materials == nullptr)
        return "this level has no materials to read";

    const AssetLease material = assets->LoadLease(path, AssetType::Material);
    const Decal decal{ .Material = MaterialOf(material) };
    const DecalPlacement placed = DecalPlacedAt(document, EntityId{}, decal, Transform3f::Identity());
    if (FaultInView(placed, *materials) == DecalFault::None)
        return {};
    return std::format("{} is not a decal material; pick one whose alpha mode is Decal", MaterialLeafName(path));
}

Decal NewDecalAt(const EditorDocument& document, EntityId entity, MaterialHandle material, const Transform3f& toWorld)
{
    Decal decal{ .Material = material };
    decal.Order = OrderAbove(DecalPlacedAt(document, entity, decal, toWorld), VisibleDecalsOf(document));
    return decal;
}

AssetLease StartPlacedDecal(const EditorDocument& document, const std::string& materialPath, const Transform3f& toWorld,
                            std::span<std::byte> component)
{
    AssetSystem* assets = document.GetAssetSystem();
    AssetLease material = assets != nullptr ? assets->LoadLease(materialPath, AssetType::Material) : AssetLease{};
    const Decal decal = NewDecalAt(document, EntityId{}, MaterialOf(material), toWorld);
    assert(component.size() == sizeof(decal));
    std::memcpy(component.data(), &decal, sizeof(decal));
    return material;
}
