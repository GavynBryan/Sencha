#pragma once

#include "logic/LogicGraphOutline.h"
#include "project/ProjectFiles.h"
#include "workspaces/TreeOutline.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What the Kairo workspace's explorers list. A group's key starts with kLogicGroupKey, and it is opened rather
// than chosen.
inline constexpr std::string_view kLogicGroupKey = "group:";

// The project's graphs, by asset path.
[[nodiscard]] std::vector<OutlineNode> LogicGraphNodes(std::span<const ProjectFile> graphs, std::string_view open);
// A graph's states, and in each what it holds, its steps and its exits, by the map's keys (LogicMapKeys.h).
[[nodiscard]] std::vector<OutlineNode> LogicElementNodes(const JsonValue& data, const LogicGraphOutline& outline,
                                                         std::span<const std::string> selected);

// Everything a state can be given.
[[nodiscard]] std::vector<OutlineNode> LogicStepNodes(const LogicGraphOutline& outline, std::size_t state);
struct LogicStepChosen
{
    // As AddLogicStepVerb offers it.
    std::string_view Choice;
    // For the state to hold, rather than for a flow.
    bool Held = false;
};
[[nodiscard]] LogicStepChosen LogicStepOfNode(std::string_view key);
