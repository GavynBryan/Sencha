#pragma once

#include "logic/LogicStepPlace.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepDesc.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;
class VocabularyCatalog;

// Which list of a state something is in, by the member that holds it.
inline constexpr std::string_view kLogicFlowSteps = "steps";
inline constexpr std::string_view kLogicStateHolds = "holds";
inline constexpr std::string_view kLogicStateExits = "exits";

// The graphs among the project's data assets, each as it is now, saved or not.
[[nodiscard]] LogicGraphLookup LogicGraphsIn(const DataDocumentStore& documents);

// What a graph's document says, however unfinished: whatever cannot be read yet is only not offered.
class LogicGraphOutline
{
public:
    LogicGraphOutline(const JsonValue& data, const VocabularyCatalog& catalog, LogicGraphLookup graphs);

    // Places name what is kept here.
    LogicGraphOutline(const LogicGraphOutline&) = delete;
    LogicGraphOutline& operator=(const LogicGraphOutline&) = delete;

    // What any step may read, beside the answers of others.
    [[nodiscard]] const AuthoringNames& Names() const { return Readable; }
    // What a variable may start as: the slots, and what they are asked.
    [[nodiscard]] const AuthoringNames& NamesAtStart() const { return Starting; }
    [[nodiscard]] const std::vector<std::string>& States() const { return StateKeys; }

    // Where the step `key` of a state stands, or one yet to be added to `list`.
    [[nodiscard]] LogicStepPlace StepAt(std::size_t state, std::string_view list, std::string key) const;

private:
    struct StateSteps
    {
        std::vector<LogicStepDesc> Steps;
        std::size_t Holds = 0;
    };

    AuthoringNames Starting;
    AuthoringNames Readable;
    LogicGraphLookup Graphs;
    std::vector<std::string> StateKeys;
    std::vector<StateSteps> StepsOf;
};
