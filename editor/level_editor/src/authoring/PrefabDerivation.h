#pragma once

#include "scene_source/SceneComposition.h"

#include <core/assets/AssetId.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// How a new prefab stands to the one it is made from (docs/editor/scene-composition.md, "New from a prefab").
enum class PrefabDerivation : std::uint8_t
{
    // It extends the original and says only what differs.
    Variant,
    // It says everything itself and never names the original.
    Copy,
};

// One asset something new is made from, and the asset path it is made at.
struct DerivedAsset
{
    std::string From;
    AssetId FromId;
    std::string To;
};

// The text of the scene made from `scene`, naming the new asset wherever the original names one of `along`.
// Nullopt, with `error` saying why, when the original does not compose.
[[nodiscard]] std::optional<std::string> DerivedSceneText(PrefabDerivation derivation, const DerivedAsset& scene,
                                                          std::span<const DerivedAsset> along,
                                                          ISceneSourceLookup& sources,
                                                          const ISceneComponentRules& rules, std::string& error);

// A data definition of `subtype` that extends `original` and changes nothing yet.
[[nodiscard]] std::string VariantDefinitionText(std::string_view subtype, std::uint32_t version,
                                                const DerivedAsset& original);
