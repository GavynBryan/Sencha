#pragma once

#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionProfile.h>
#include <logic/selection/SelectionRun.h>
#include <logic/selection/SelectionTable.h>
#include <logic/selection/SelectionTableDesc.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// An exit as the agent in one state meets it. Its options are those of the profile's selection table.
struct BoundDecisionExit
{
    std::uint32_t To = 0;
    // The option whose requirements are its conditions; none when it has no conditions.
    std::optional<std::uint32_t> Condition{};
    std::optional<DecisionExitEvent> On{};
    // The option that must be done; none when any will do.
    std::optional<std::uint32_t> Tactic{};
    bool Interrupts = false;
};

struct BoundDecisionState
{
    std::string Name;
    SelectionGroup Tactics;
    float StayAtLeast = 0.0f;
    // Every way out in the order they are looked at: from any state, then its own.
    std::vector<BoundDecisionExit> Exits;
    // Some exit may be taken while an ability that commits runs.
    bool Interruptible = false;
};

// A profile's states laid out in one selection table: every state's tactics in the order listed, then one
// option for each exit's conditions, so that all of them share one set of questions.
struct DecisionStateGraph
{
    std::vector<BoundDecisionState> States;
    std::uint32_t Start = 0;
    std::vector<DecisionTacticUse> Tactics;
    // What the table calls each tactic: "combat/flank", or "flank" when there are no states.
    std::vector<std::string> TacticNames;
    std::vector<SelectionOptionDesc> Conditions;
    // The table's questions that `decision.state_seconds` answers, once FindStateTimeQuestions has.
    std::vector<std::uint32_t> StateTimeQuestions;

    [[nodiscard]] const BoundDecisionState* At(std::uint32_t state) const
    {
        return state < States.size() ? &States[state] : nullptr;
    }
};

// For a profile that Finish passed. One that lists its tactics without states has one state it never leaves.
[[nodiscard]] DecisionStateGraph MakeDecisionStateGraph(const DecisionProfile& profile);
// The one state of an agent that decides from a table.
[[nodiscard]] DecisionStateGraph MakeDecisionStateGraph(const SelectionTable& table);

void FindStateTimeQuestions(DecisionStateGraph& graph, const SelectionTable& table);

// What the author should know though the agent can still decide: a state nothing leads to, one it can be stuck
// in with nothing to do, and a condition true for less time than passes between decisions. `table` is the one
// the graph is laid out in, bound against `queries`, which may be null when it asks nothing.
[[nodiscard]] std::vector<std::string> FindDecisionStateProblems(const DecisionStateGraph& graph,
                                                                 const SelectionTable& table,
                                                                 const AuthoredQueryRegistry* queries,
                                                                 float decisionSeconds);
