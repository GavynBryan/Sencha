#pragma once

#include <core/json/JsonValue.h>

#include <string>
#include <string_view>
#include <vector>

class AssetRegistry;
class DataDocumentStore;
class World;

struct LogicGraphProblem
{
    // What it is about, as a path into the document: "$.data.states[0].steps[2]", or the root.
    std::string Path;
    std::string Message;
};

// What stops a graph's working data from running: read, then resolved against what `names` declares and the
// graphs it runs, as their documents stand. `path` is the asset's own.
[[nodiscard]] std::vector<LogicGraphProblem> CheckLogicGraph(const JsonValue& data, std::string_view path,
                                                             const World& names, const AssetRegistry& assets,
                                                             const DataDocumentStore& documents);
