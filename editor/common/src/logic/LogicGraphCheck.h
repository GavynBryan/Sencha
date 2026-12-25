#pragma once

#include <core/assets/AssetLease.h>
#include <core/json/JsonValue.h>

#include <string>
#include <string_view>
#include <vector>

class World;
struct RuntimeAssets;

struct LogicGraphProblem
{
    // What it is about, as a path into the document: "$.data.states[0].steps[2]", or the root.
    std::string Path;
    std::string Message;
};

// What stops a graph's working data from running: read, then resolved against what `names` declares and the
// graphs it runs. `path` is the asset's own. `runs` becomes the leases of those graphs: kept until the next
// check, they are not loaded again for every edit.
[[nodiscard]] std::vector<LogicGraphProblem> CheckLogicGraph(const JsonValue& data, std::string_view path,
                                                             const World& names, RuntimeAssets& assets,
                                                             std::vector<AssetLease>& runs);
