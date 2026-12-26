#pragma once

#include <authored/AuthoredParameters.h>
#include <logic/graph/CompiledLogicGraph.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepCompiler.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The graph at `path` with the settings given for it, or null once it has said why not.
[[nodiscard]] std::shared_ptr<const LogicGraphDesc> FindLogicGraph(const DataAssetCache* assets, std::string_view path,
                                                                   std::span<const AuthoredParameterValue> given,
                                                                   std::vector<std::string>& errors);
// The same for a graph already read, which goes by `path` among those it runs.
[[nodiscard]] bool CompileLogicGraph(const LogicGraphDesc& graph, std::string_view path,
                                     const LogicStepEnvironment& environment, CompiledLogicGraph& out,
                                     std::vector<std::string>& errors);

// What every step of a graph may read: its own entity, then each slot. No inputs yet.
[[nodiscard]] std::vector<AuthoredName> LogicGraphNames(std::span<const LogicSlot> slots);

// Unfolds and resolves the graph at `path`. All of it or none: false when anything
// did not resolve, with every problem in `errors`.
[[nodiscard]] bool CompileLogicGraph(std::string_view path, std::span<const AuthoredParameterValue> given,
                                     const LogicStepEnvironment& environment, CompiledLogicGraph& out,
                                     std::vector<std::string>& errors);
