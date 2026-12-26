#pragma once

#include <logic/decision/DecisionAction.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionStateGraph.h>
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
// of the state's own time is answered as it will be.
std::optional<std::uint32_t> TakeExit(const DecisionStateGraph& graph, DecisionAgent& agent,
                                      const DecisionProgress& progress, SelectionRun& run,
                                      std::vector<DecisionExitOutcome>& outcomes);

// Whether `running`, the action of the agent's option, holds it for as long as its ability lives. One that an exit
// has taken the agent away from does not.
[[nodiscard]] bool HoldsWhileItLives(const DecisionStateGraph& graph, const DecisionAgent& agent, const DecisionAction* running);

// An option and what it does; no action for no option.
struct OptionAction
{
    std::uint32_t Option = 0;
    const DecisionAction* Action = nullptr;
};

// Whether an agent that turns from `had` to `chosen`, a tactic of `state`, goes on with what it does. A tactic another
// state lists goes on as its like in this one; two alike in one state are two.
[[nodiscard]] bool GoesOn(const BoundDecisionState& state, OptionAction had, OptionAction chosen);

struct DecisionOutcome
{
    // The exit taken, by its index in the state the agent was in.
    std::optional<std::uint32_t> Exit{};
    // The agent goes on with what it runs, which commits, so nothing was weighed.
    bool Held = false;
    // What it chose in the state it is in now, unless held.
    SelectionResult Choice{};
};

// One decision: an exit if one is open, then a tactic of the state the agent is in.
[[nodiscard]] DecisionOutcome ChooseTactic(const DecisionStateGraph& graph, DecisionAgent& agent,
                                           const DecisionProgress& progress, SelectionRun& run,
                                           std::vector<DecisionExitOutcome>& outcomes);
