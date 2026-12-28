#pragma once

#include "scene_source/SceneComposition.h"

#include <core/assets/AssetRef.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// How a new prefab stands to the one it is made from (docs/editor/scene-composition.md, "New from a prefab").
enum class PrefabDerivation : std::uint8_t
{
    // It extends the original and says only what differs.
    Variant,
    // It says what the original says, and never names it: what the original is built from, it is built from too.
    Copy,
};

// One asset something new is made from, and the asset path and id it is made with.
struct DerivedAsset
{
    std::string From;
    AssetId FromId;
    std::string To;
    AssetId ToId = {};
};

// What a prefab is read through: the scenes it composes from, how their components merge, and where each asset it
// names is now, whatever the reference says.
struct PrefabContent
{
    ISceneSourceLookup& Scenes;
    const ISceneComponentRules& Rules;
    std::function<AssetRef(AssetRef)> Current;
};

// The text of the scene made from `scene`, naming the new asset wherever the original comes to name one of `along`.
// Nullopt, with `error` saying why, when the original does not compose or something new would go unused.
[[nodiscard]] std::optional<std::string> DerivedSceneText(PrefabDerivation derivation, const DerivedAsset& scene,
                                                          std::span<const DerivedAsset> along,
                                                          const PrefabContent& content, std::string& error);

// A data definition of `subtype` that extends `original` and changes nothing yet.
[[nodiscard]] std::string VariantDefinitionText(std::string_view subtype, std::uint32_t version,
                                                const DerivedAsset& original);
