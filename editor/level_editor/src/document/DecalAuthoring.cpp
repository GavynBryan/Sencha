#include "DecalAuthoring.h"

#include "DecalCrowding.h"
#include "document/DecalPlacement.h"
#include "document/EditorDocument.h"
#include "project/MaterialLibrary.h"

#include <assets/runtime/AssetSystem.h>
#include <assets/texture/TextureCache.h>
#include <render/MaterialCache.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <format>

namespace
{
MaterialHandle MaterialOf(const AssetLease& lease)
{
    return MaterialHandle::FromToken(lease.OpaqueToken());
}

RenderExtent PictureOf(const EditorDocument& document, MaterialHandle handle)
{
    const MaterialCache* materials = document.GetMaterials();
    const Material* material = materials != nullptr ? materials->Get(handle) : nullptr;
    const TextureCache* textures = document.GetTextures();
    if (material == nullptr || textures == nullptr)
        return {};
    for (const TextureCacheHandle& held : materials->TexturesHeldBy(handle))
        if (textures->GetBindlessIndex(held.GetToken()).Value == material->BaseColorTextureIndex)
            return textures->GetExtent(held.GetToken());
    return {};
}
} // namespace

std::string WhyNotADecal(const std::string& path, EntityId landedOn, const EditorDocument& document)
{
    if (path.empty())
        return "pick a decal material first";
    AssetSystem* assets = document.GetAssetSystem();
    const MaterialCache* materials = document.GetMaterials();
    if (assets == nullptr || materials == nullptr)
        return "this level has no materials to read";

    const AssetLease material = assets->LoadLease(path, AssetType::Material);
    const Decal decal{ .Material = MaterialOf(material) };
    const EntityId parent = DecalParentOn(document, landedOn);
    const DecalFault fault =
        FaultInView(DecalPlacementUnder(document, parent, decal, Transform3f::Identity()), *materials);
    if (fault == DecalFault::None)
        return {};
    if (fault == DecalFault::MovesWithoutAMesh)
        return "physics moves this, and it has no mesh for a picture to lie on";
    return std::format("{} is not a decal material; pick one whose alpha mode is Decal", MaterialLeafName(path));
}

Vec2d DecalSizeFor(RenderExtent picture)
{
    if (picture.IsEmpty())
        return Decal{}.Size;
    const Vec2d pixels(static_cast<float>(picture.Width), static_cast<float>(picture.Height));
    return pixels / std::max(pixels.X, pixels.Y);
}

Decal NewDecalAt(const EditorDocument& document, EntityId parent, MaterialHandle material, const Transform3f& toWorld,
                 std::span<const DecalPlacement> others)
{
    Decal decal{ .Material = material, .Size = DecalSizeFor(PictureOf(document, material)) };
    decal.Order = OrderAbove(DecalPlacementUnder(document, parent, decal, toWorld), others);
    return decal;
}

AssetLease InitializePlacedDecal(const EditorDocument& document, const std::string& materialPath, EntityId parent,
                                 const Transform3f& toWorld, std::span<std::byte> component)
{
    AssetSystem* assets = document.GetAssetSystem();
    AssetLease material = assets != nullptr ? assets->LoadLease(materialPath, AssetType::Material) : AssetLease{};
    const Decal decal = NewDecalAt(document, parent, MaterialOf(material), toWorld, VisibleDecalsOf(document));
    assert(component.size() == sizeof(decal));
    std::memcpy(component.data(), &decal, sizeof(decal));
    return material;
}
