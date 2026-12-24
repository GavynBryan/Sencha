#pragma once

#include "DecisionStateGraph.h"

#include <logic/decision/DecisionAgent.h>
#include <logic/selection/SelectionRun.h>

#include <cstdint>
#include <optional>
#include <vector>

// What became of an exit in one decision.
enum class DecisionExitOutcome : std::uint8_t
{
    // An exit before it was taken.
    NotReached,
    Taken,
    // What it waits for has not happened.
    NotNow,
    // The state must be stayed in longer, or its ability commits, and the exit does not interrupt.
    MustStay,
    ConditionFailed,
    // Nothing in the state it leads to could run.
    NothingToRun,
};

// What a decision found of the tactic the agent was running.
struct DecisionProgress
{
    // The option whose ability has ended since the last decision.
    std::optional<std::uint32_t> Ended{};
    // Its ability runs, and commits.
    bool Committed = false;
};

// Takes the first exit of the agent's state that can be taken, and says which; none leaves the agent where it
// was. `outcomes` gets one entry per exit. Each state is tried by entering it, so that what its tactics ask
// of the state's own time is answered as it will be, and `run` asks again after.
std::optional<std::uint32_t> TakeExit(const DecisionStateGraph& graph, DecisionAgent& agent,
                                      const DecisionProgress& progress, SelectionRun& run,
                                      std::vector<DecisionExitOutcome>& outcomes);
