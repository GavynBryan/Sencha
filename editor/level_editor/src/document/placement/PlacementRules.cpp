#include "PlacementRules.h"

#include "document/DecalAuthoring.h"
#include "document/DecalPlacement.h"

#include <algorithm>

namespace
{
constexpr ResourceRole kDecalMaterial[] = { { .Role = "Material", .Type = AssetType::Material, .Primary = true } };

constexpr PlacementRules kRulesByComponent[] = {
    { .Key = ComponentDefinition<Decal>::Identity,
      .Pose = PlacementPose::LyingOnSurface,
      .PlacedWith = kDecalMaterial,
      .Refusal = WhyNotADecal,
      .ParentOn = DecalParentOn,
      .Initialize = InitializePlacedDecal },
};
constexpr PlacementRules kDefaultRules{};
} // namespace

const PlacementRules& PlacementRulesOf(std::string_view key)
{
    const auto found = std::ranges::find(kRulesByComponent, key, &PlacementRules::Key);
    return found != std::ranges::end(kRulesByComponent) ? *found : kDefaultRules;
}
