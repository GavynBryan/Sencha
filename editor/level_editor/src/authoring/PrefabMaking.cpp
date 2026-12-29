#include "authoring/PrefabMaking.h"

#include "data/DataDocumentStore.h"
#include "decision/DecisionProfileData.h"
#include "project/ProjectFileSteps.h"
#include "scene_source/Json5Convert.h"
#include "text/PathLeaf.h"

#include <core/assets/AssetRefCodec.h>
#include <core/json/JsonFormat.h>

#include <algorithm>
#include <format>

namespace
{
// The definition's text as a new asset's, or nullopt with why.
std::optional<std::string> DerivedDefinitionText(PrefabDerivation how, const DerivedAsset& definition,
                                                 const DataDocumentStore& documents, std::string& error)
{
    if (const DataDocument* open = documents.Find(definition.From);
        how == PrefabDerivation::Copy && open != nullptr && (open->IsDirty() || open->IsEditing()))
    {
        error = std::format("{} has unsaved changes; save them first.", PathLeaf(definition.From));
        return std::nullopt;
    }
    std::optional<JsonValue> root = documents.CurrentRoot(definition.From);
    const DataAssetTypeRegistration* type = documents.Types().Find(documents.SubtypeOf(definition.From));
    if (!root.has_value() || !root->IsObject() || type == nullptr)
    {
        error = std::format("{} could not be read.", PathLeaf(definition.From));
        return std::nullopt;
    }
    if (how == PrefabDerivation::Variant)
        return VariantDefinitionText(type->Name, type->CurrentVersion, definition);
    // A new prefab uses its copy, which an abstract one could not be.
    std::erase_if(root->AsObject(), [](const auto& member) { return member.first == "abstract"; });
    return JsonFormat(*root);
}
} // namespace

std::optional<std::vector<NamedDefinition>> DefinitionsOfPrefab(std::string_view assetPath,
                                                                ISceneSourceLookup& sources,
                                                                const ISceneComponentRules& rules,
                                                                const DataDocumentStore& documents, std::string& error)
{
    const SceneSourceDocument* prefab = sources.Find(assetPath);
    if (prefab == nullptr)
    {
        error = std::format("{} could not be read.", PathLeaf(assetPath));
        return std::nullopt;
    }
    const std::optional<SceneCompositionResult> composed = ResolveSceneComposition(*prefab, sources, &error, &rules);
    if (!composed.has_value())
        return std::nullopt;

    std::vector<NamedDefinition> definitions;
    for (const ResolvedSceneEntity& entity : composed->Entities)
        for (const AssetRef& written : CollectAssetRefs(Json5ToJson(entity.Components)))
        {
            const AssetRef named = documents.Current(written);
            const std::string subtype = documents.SubtypeOf(named.Path);
            const DataSchema* schema = documents.SchemaOf(subtype);
            if (schema == nullptr || std::ranges::find(definitions, named.Path, &NamedDefinition::AssetPath) != definitions.end())
                continue;
            const bool abstract = documents.IsAbstract(named.Path);
            definitions.push_back({ named.Path, named.Id, abstract || HoldsDecisionProfile(*schema), abstract });
        }
    return definitions;
}

std::string MakePrefab(const PrefabOrder& order, ISceneSourceLookup& sources, const ISceneComponentRules& rules,
                       const DataDocumentStore& documents, ProjectFileSteps& files)
{
    std::string error;
    DerivedAsset prefab = order.Scene;
    prefab.ToId = files.FreeIdAt(prefab.To);
    std::vector<DerivedAsset> along = order.Along;
    std::vector<NewAssetFile> made;
    for (DerivedAsset& definition : along)
    {
        definition.ToId = files.FreeIdAt(definition.To);
        std::optional<std::string> text = DerivedDefinitionText(order.How, definition, documents, error);
        if (!text.has_value())
            return error;
        made.push_back({ definition.To, definition.ToId, std::move(*text) });
    }
    const PrefabContent content{ sources, rules, [&](AssetRef ref) { return documents.Current(std::move(ref)); } };
    std::optional<std::string> scene = DerivedSceneText(order.How, prefab, along, content, error);
    if (!scene.has_value())
        return error;
    made.push_back({ prefab.To, prefab.ToId, std::move(*scene) });
    return files.Make(std::format("New {}", PathLeaf(prefab.To)), made);
}
