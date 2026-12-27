#include "authoring/PrefabDerivation.h"

#include "scene_source/Json5Composition.h"
#include "scene_source/Json5Convert.h"
#include "text/PathLeaf.h"

#include <core/assets/AssetRefCodec.h>
#include <core/composition/CompositionPatch.h>
#include <core/json/JsonFormat.h>
#include <core/json/JsonValue.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
using CurrentRef = std::function<AssetRef(AssetRef)>;

// An object is a reference when it states an id; one with only a path may be a component with such a field.
bool IsReferenceObject(const Json5Value& value)
{
    return value.IsObject() && value.Find("id") != nullptr && AssetRefFromJson(Json5ToJson(value)).has_value();
}

const DerivedAsset* NewAssetFor(const Json5Value& reference, std::span<const DerivedAsset> along,
                                const CurrentRef& current)
{
    const std::optional<AssetRef> written = AssetRefFromJson(Json5ToJson(reference));
    if (!written.has_value())
        return nullptr;
    const auto named = std::ranges::find(along, current(*written).Path, &DerivedAsset::From);
    return named != along.end() ? &*named : nullptr;
}

void NameNewAssets(Json5Value& value, std::span<const DerivedAsset> along, const CurrentRef& current)
{
    if (value.IsString() || IsReferenceObject(value))
    {
        if (const DerivedAsset* made = NewAssetFor(value, along, current))
        {
            Json5Value reference = Json5FromJson(AssetRefToJson({ .Path = made->To, .Id = made->ToId }));
            reference.LeadingComments = std::move(value.LeadingComments);
            value = std::move(reference);
        }
        return;
    }
    for (Json5Value& element : value.Elements)
        NameNewAssets(element, along, current);
    for (auto& [key, member] : value.Members)
    {
        // A path beside no id stays a bare path: it may be half of a reference.
        const bool barePath = key == "path" && member.IsString();
        if (!barePath)
            NameNewAssets(member, along, current);
        else if (const DerivedAsset* made = NewAssetFor(member, along, current))
            member.Text = made->To;
    }
}

// Adds to `patch` what `beneath` states and it does not.
void LayBeneath(Json5Value& patch, Json5Value beneath)
{
    for (auto& [key, value] : beneath.Members)
    {
        Json5Value* stated = patch.FindMutable(key);
        if (stated == nullptr)
            patch.Members.emplace_back(key, std::move(value));
        else if (stated->IsObject() && value.IsObject() && !IsReferenceObject(value))
            LayBeneath(*stated, std::move(value));
    }
}

template <typename Key>
Json5Value& PatchAt(std::vector<std::pair<Key, Json5Value>>& patches, const Key& key)
{
    const auto found = std::ranges::find(patches, key, &std::pair<Key, Json5Value>::first);
    return found != patches.end() ? found->second : patches.emplace_back(key, Json5Value::MakeObject()).second;
}

// Where `scene` says what differs in `entity`, one it takes from another scene; null for an entity it defines itself.
Json5Value* PatchFor(SceneSourceDocument& scene, const ResolvedSceneEntity& entity)
{
    if (!entity.Instance.IsValid())
        return entity.IsInherited ? &PatchAt(scene.InheritedPatches, entity.Id) : nullptr;
    const auto placement = std::ranges::find(scene.Instances, SceneInstanceId{ entity.Path.Elements.front() },
                                             &SceneInstanceRecord::Id);
    if (placement == scene.Instances.end())
        return nullptr;
    const SceneElementPath within{ { entity.Path.Elements.begin() + 1, entity.Path.Elements.end() } };
    return &PatchAt(placement->Patches, within);
}

void NameNewAssetsInOwnText(SceneSourceDocument& scene, std::span<const DerivedAsset> along, const CurrentRef& current)
{
    for (SceneSourceEntity& entity : scene.Entities)
        NameNewAssets(entity.Components, along, current);
    for (auto& [id, patch] : scene.InheritedPatches)
        NameNewAssets(patch, along, current);
    for (SceneInstanceRecord& instance : scene.Instances)
    {
        for (auto& [path, patch] : instance.Patches)
            NameNewAssets(patch, along, current);
        for (SceneAddedEntity& added : instance.AddedEntities)
            NameNewAssets(added.Components, along, current);
    }
}

// What makes `source` name the new assets, or nullopt when it names none of the originals.
std::optional<Json5Value> RenamingPatch(const Json5Value& source, std::span<const DerivedAsset> along,
                                        const PrefabContent& content)
{
    Json5Value wanted = source;
    NameNewAssets(wanted, along, content.Current);
    return PatchFrom(source, wanted, &content.Rules.EntitySchema());
}

std::optional<SceneSourceDocument> CopyOf(SceneSourceDocument scene, std::span<const DerivedAsset> along,
                                          const PrefabContent& content, std::string& error)
{
    scene.Abstract = false;
    NameNewAssetsInOwnText(scene, along, content.Current);
    // What still names an original comes from a base, a fragment or a placed prefab, so the copy has to say otherwise.
    const std::optional<SceneCompositionResult> composed =
        ResolveSceneComposition(scene, content.Scenes, &error, &content.Rules);
    if (!composed.has_value())
        return std::nullopt;
    for (const ResolvedSceneEntity& entity : composed->Entities)
        if (std::optional<Json5Value> renaming = RenamingPatch(entity.SourceComponents, along, content))
            if (Json5Value* patch = PatchFor(scene, entity))
                LayBeneath(*patch, std::move(*renaming));
    return scene;
}

std::optional<SceneSourceDocument> VariantOf(const SceneSourceDocument& original, const DerivedAsset& scene,
                                             std::span<const DerivedAsset> along, const PrefabContent& content,
                                             std::string& error)
{
    const std::optional<SceneCompositionResult> composed =
        ResolveSceneComposition(original, content.Scenes, &error, &content.Rules);
    if (!composed.has_value())
        return std::nullopt;
    SceneSourceDocument variant;
    variant.Extends = scene.From;
    variant.ExtendsId = scene.FromId;
    for (const ResolvedSceneEntity& entity : composed->Entities)
        if (std::optional<Json5Value> patch = RenamingPatch(entity.Components, along, content))
            variant.InheritedPatches.emplace_back(entity.Id, std::move(*patch));
    std::ranges::sort(variant.InheritedPatches, {}, [](const auto& patch) { return patch.first.Value; });
    return variant;
}

// Why `made` does not use every new asset in place of its original; empty when it does.
std::string LeftUnused(const SceneSourceDocument& made, std::span<const DerivedAsset> along,
                       const PrefabContent& content)
{
    std::string error;
    const std::optional<SceneCompositionResult> composed =
        ResolveSceneComposition(made, content.Scenes, &error, &content.Rules);
    if (!composed.has_value())
        return error;
    std::vector<std::string> named;
    for (const ResolvedSceneEntity& entity : composed->Entities)
        for (const AssetRef& reference : CollectAssetRefs(Json5ToJson(entity.Components)))
        {
            // A new asset is not in the project yet, where its path may still lead to a file renamed from it.
            const auto own = std::ranges::find(along, reference.Id, &DerivedAsset::ToId);
            named.push_back(reference.Id.IsValid() && own != along.end() ? own->To : content.Current(reference).Path);
        }
    for (const DerivedAsset& asset : along)
    {
        if (std::ranges::find(named, asset.To) == named.end())
            return std::format("Nothing in the new prefab would use {}.", PathLeaf(asset.To));
        if (std::ranges::find(named, asset.From) != named.end())
            return std::format("The new prefab would still use {}.", PathLeaf(asset.From));
    }
    return {};
}
} // namespace

std::optional<std::string> DerivedSceneText(PrefabDerivation derivation, const DerivedAsset& scene,
                                            std::span<const DerivedAsset> along, const PrefabContent& content,
                                            std::string& error)
{
    const SceneSourceDocument* original = content.Scenes.Find(scene.From);
    if (original == nullptr)
    {
        error = std::format("{} could not be read.", scene.From);
        return std::nullopt;
    }
    const std::optional<SceneSourceDocument> made = derivation == PrefabDerivation::Copy
                                                        ? CopyOf(*original, along, content, error)
                                                        : VariantOf(*original, scene, along, content, error);
    if (!made.has_value())
        return std::nullopt;
    if (error = LeftUnused(*made, along, content); !error.empty())
        return std::nullopt;
    return WriteSceneSource(*made);
}

std::string VariantDefinitionText(std::string_view subtype, std::uint32_t version, const DerivedAsset& original)
{
    JsonValue::Object definition;
    definition.emplace_back("type", JsonValue(std::string(subtype)));
    definition.emplace_back("version", JsonValue(static_cast<double>(version)));
    definition.emplace_back("extends", AssetRefToJson({ .Path = original.From, .Id = original.FromId }));
    definition.emplace_back("data", JsonValue(JsonValue::Object{}));
    return JsonFormat(JsonValue(std::move(definition)));
}
