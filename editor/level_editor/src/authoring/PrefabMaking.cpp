#include "authoring/PrefabMaking.h"

#include "data/DataDocumentStore.h"
#include "decision/DecisionProfileData.h"
#include "project/ProjectFileSteps.h"
#include "project/ReferenceIndex.h"
#include "scene_source/Json5Writer.h"
#include "text/PathLeaf.h"

#include <core/json/JsonFormat.h>

#include <algorithm>
#include <format>

namespace
{
// The definition's text as a new asset's, or nullopt with why.
std::optional<std::string> DerivedDefinitionText(PrefabDerivation how, const DerivedAsset& definition,
                                                 const DataDocumentStore& documents, std::string& error)
{
    const std::optional<JsonValue> root = documents.CurrentRoot(definition.From);
    const DataAssetTypeRegistration* type = documents.Types().Find(documents.SubtypeOf(definition.From));
    if (!root.has_value() || type == nullptr)
    {
        error = std::format("{} could not be read.", PathLeaf(definition.From));
        return std::nullopt;
    }
    return how == PrefabDerivation::Copy ? JsonFormat(*root)
                                         : VariantDefinitionText(type->Name, type->CurrentVersion, definition);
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
        for (const AssetRef& written : ReferencesIn(Json5Write(entity.Components)))
        {
            const AssetRef named = documents.Current(written);
            const std::string subtype = documents.SubtypeOf(named.Path);
            const DataSchema* schema = documents.SchemaOf(subtype);
            if (schema == nullptr || std::ranges::find(definitions, named.Path, &NamedDefinition::AssetPath) != definitions.end())
                continue;
            definitions.push_back({ named.Path, named.Id, HoldsDecisionProfile(*schema) });
        }
    return definitions;
}

std::string MakePrefab(const PrefabOrder& order, ISceneSourceLookup& sources, const ISceneComponentRules& rules,
                       const DataDocumentStore& documents, ProjectFileSteps& files)
{
    std::string error;
    std::vector<NewAssetFile> made;
    for (const DerivedAsset& definition : order.Along)
    {
        std::optional<std::string> text = DerivedDefinitionText(order.How, definition, documents, error);
        if (!text.has_value())
            return error;
        made.push_back({ definition.To, std::move(*text) });
    }
    std::optional<std::string> scene = DerivedSceneText(order.How, order.Scene, order.Along, sources, rules, error);
    if (!scene.has_value())
        return error;
    made.push_back({ order.Scene.To, std::move(*scene) });
    return files.Make(std::format("New {}", PathLeaf(order.Scene.To)), made);
}
