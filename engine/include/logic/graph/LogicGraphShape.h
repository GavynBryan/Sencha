#pragma once

#include <logic/graph/LogicGraphDesc.h>

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// What the wires of a graph alone say about it: that no flow can hang, that every
// step can be reached, and how much it can ask for. docs/gameplay/logic-graphs.md, "Limits".

inline constexpr std::size_t kMostLogicStates = 32;
inline constexpr std::size_t kMostLogicSteps = 256;
inline constexpr std::size_t kMostLogicStepsUnfolded = 1024;
inline constexpr std::size_t kMostLogicFlows = 64;
inline constexpr std::size_t kMostLogicSlots = 16;
inline constexpr std::size_t kMostLogicVariables = 64;
inline constexpr std::size_t kMostLogicExits = 256;
inline constexpr std::size_t kLongestLogicRun = 4096;

// Each counts what the graphs it runs add.
struct LogicGraphMeasure
{
    std::size_t Steps = 0;
    // The most that can run at once.
    std::size_t Flows = 0;
    // The most steps it could run in a tick with each of its flows begun once: no flow comes to a
    // step twice without a wait between, except once for each entity of a list.
    std::size_t LongestRun = 0;
    // It can end in the tick it starts.
    bool EndsAtOnce = false;
};

// The graphs run by steps of the one measured. A step that is not here takes time.
using LogicGraphsWithin = std::unordered_map<const LogicStepDesc*, LogicGraphMeasure>;

// Null once it has reported every problem.
[[nodiscard]] std::optional<LogicGraphMeasure> MeasureLogicGraph(const LogicGraphDesc& graph,
                                                                 const LogicGraphsWithin& within,
                                                                 std::vector<std::string>& errors);
