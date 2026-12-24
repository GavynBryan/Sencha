#include "ComponentPlacing.h"

#include "document/DecalAuthoring.h"
#include "document/DecalPlacement.h"

#include <algorithm>

namespace
{
constexpr ResourceRole kDecalMaterial[] = { { .Role = "Material", .Type = AssetType::Material, .Primary = true } };

constexpr ComponentPlacing kPlacings[] = {
    { .Key = ComponentDefinition<Decal>::Identity,
      .Pose = PlacementPose::LyingOnSurface,
      .PlacedWith = kDecalMaterial,
      .Refusal = WhyNotADecal,
      .ParentOn = DecalParentOn,
      .Start = StartPlacedDecal },
};
constexpr ComponentPlacing kAsksForNothing{};
} // namespace

const ComponentPlacing& PlacingOf(std::string_view key)
{
    const auto found = std::ranges::find(kPlacings, key, &ComponentPlacing::Key);
    return found != std::ranges::end(kPlacings) ? *found : kAsksForNothing;
}
