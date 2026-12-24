#pragma once

#include <authored/AuthoredDataRead.h>
#include <logic/selection/SelectionTableDesc.h>

#include <array>
#include <string>

// What a rule may ask about, by the index a selection table gives it: the agent, and its target.
inline const std::array<std::string, 2> kDecisionEntities{ "querier", "target" };

// A selection table's consideration as a tactic or a profile writes it.
// Docs: docs/gameplay/decision-agent.md, "Tactics".
struct DecisionRule
{
    SelectionConsiderationDesc Consideration;

    bool operator==(const DecisionRule&) const = default;
};

template<>
struct AuthoredValueTraits<DecisionRule>
{
    static void Describe(DataFieldSchema& field);
    // Rules are read from files; no query answers with one.
    static AuthoredValue Encode(const DecisionRule&) { return {}; }
    static bool ReadData(const JsonValue& value, DecisionRule& out, AuthoredDataReading& reading);
};
