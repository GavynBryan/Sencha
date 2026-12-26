#include "authoring/PrefabDerivation.h"

#include "scene_source/Json5Composition.h"

#include <core/composition/CompositionPatch.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kId = "id";
constexpr std::string_view kPath = "path";

Json5Value ReferenceTo(std::string_view assetPath)
{
    Json5Value reference = Json5Value::MakeObject();
    reference.Members.emplace_back(kId, Json5Value(AssetIdToString(AssetIdOfPath(assetPath))));
    reference.Members.emplace_back(kPath, Json5Value(std::string(assetPath)));
    return reference;
}

// Whether `value` is a reference to `asset`, in either form one is written. An id decides where there is one.
bool NamesAsset(const Json5Value& value, const DerivedAsset& asset)
{
    if (value.IsString())
        return value.Text == asset.From;
    const Json5Value* path = value.IsObject() ? value.Find(kPath) : nullptr;
    if (path == nullptr || !path->IsString())
        return false;
    const Json5Value* id = value.Find(kId);
    return id != nullptr && id->IsString() ? id->Text == AssetIdToString(asset.FromId) : path->Text == asset.From;
}

void NameNewAssets(Json5Value& value, std::span<const DerivedAsset> along)
{
    const auto named = std::ranges::find_if(along, [&](const DerivedAsset& asset) { return NamesAsset(value, asset); });
    if (named != along.end())
    {
        Json5Value reference = ReferenceTo(named->To);
        reference.LeadingComments = std::move(value.LeadingComments);
        value = std::move(reference);
        return;
    }
    for (Json5Value& element : value.Elements)
        NameNewAssets(element, along);
    for (Json5Value::Member& member : value.Members)
        NameNewAssets(member.second, along);
}

SceneSourceDocument CopyOf(SceneSourceDocument scene, std::span<const DerivedAsset> along)
{
    for (SceneSourceEntity& entity : scene.Entities)
        NameNewAssets(entity.Components, along);
    for (auto& [id, patch] : scene.InheritedPatches)
        NameNewAssets(patch, along);
    for (SceneInstanceRecord& instance : scene.Instances)
    {
        for (auto& [path, patch] : instance.Patches)
            NameNewAssets(patch, along);
        for (SceneAddedEntity& added : instance.AddedEntities)
            NameNewAssets(added.Components, along);
    }
    return scene;
}

SceneSourceDocument VariantOf(const SceneCompositionResult& composed, const DerivedAsset& scene,
                              std::span<const DerivedAsset> along, const ISceneComponentRules& rules)
{
    SceneSourceDocument variant;
    variant.Extends = scene.From;
    variant.ExtendsId = scene.FromId;
    for (const ResolvedSceneEntity& entity : composed.Entities)
    {
        Json5Value wanted = entity.Components;
        NameNewAssets(wanted, along);
        if (std::optional<Json5Value> patch = PatchFrom(entity.Components, wanted, &rules.EntitySchema()))
            variant.InheritedPatches.emplace_back(entity.Id, std::move(*patch));
    }
    std::ranges::sort(variant.InheritedPatches, {}, [](const auto& patch) { return patch.first.Value; });
    return variant;
}
} // namespace

std::optional<std::string> DerivedSceneText(PrefabDerivation derivation, const DerivedAsset& scene,
                                            std::span<const DerivedAsset> along, ISceneSourceLookup& sources,
                                            const ISceneComponentRules& rules, std::string& error)
{
    const SceneSourceDocument* original = sources.Find(scene.From);
    if (original == nullptr)
    {
        error = std::format("{} could not be read.", scene.From);
        return std::nullopt;
    }
    if (derivation == PrefabDerivation::Copy)
        return WriteSceneSource(CopyOf(*original, along));
    const std::optional<SceneCompositionResult> composed = ResolveSceneComposition(*original, sources, &error, &rules);
    if (!composed.has_value())
        return std::nullopt;
    return WriteSceneSource(VariantOf(*composed, scene, along, rules));
}

std::string VariantDefinitionText(std::string_view subtype, std::uint32_t version, const DerivedAsset& original)
{
    return std::format("{{\n  \"type\": \"{}\",\n  \"version\": {},\n"
                       "  \"extends\": {{ \"id\": \"{}\", \"path\": \"{}\" }},\n  \"data\": {{}}\n}}\n",
                       subtype, version, AssetIdToString(original.FromId), original.From);
}
