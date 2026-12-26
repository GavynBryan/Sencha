#pragma once

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <string_view>
#include <vector>

class AssetRegistry;
class DataDocumentStore;
class World;

// What stops a graph's working data from running: read, then resolved against what `names` declares and the
// graphs it runs, as their documents stand. `path` is the asset's own; an error's is of the state or step it is about.
[[nodiscard]] std::vector<DataValidationError> CheckLogicGraph(const JsonValue& data, std::string_view path,
                                                               const World& names, const AssetRegistry& assets,
                                                               const DataDocumentStore& documents);
