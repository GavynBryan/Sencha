#pragma once

#include "authoring/PrefabCreation.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;
class ProjectFileSteps;

// The data definitions the prefab at `assetPath` comes to name once composed, each once, in the order it names them.
// One that holds a decision profile comes along: enemies that share a profile cannot be told apart. Nullopt, with
// `error` saying why, when the prefab does not compose.
[[nodiscard]] std::optional<std::vector<NamedDefinition>> DefinitionsOfPrefab(std::string_view assetPath,
                                                                              ISceneSourceLookup& sources,
                                                                              const ISceneComponentRules& rules,
                                                                              const DataDocumentStore& documents,
                                                                              std::string& error);

// Makes everything `order` asks for as one step, or says why nothing was made.
[[nodiscard]] std::string MakePrefab(const PrefabOrder& order, ISceneSourceLookup& sources,
                                     const ISceneComponentRules& rules, const DataDocumentStore& documents,
                                     ProjectFileSteps& files);
