#pragma once

#include "vocabulary/AuthoringNames.h"

#include <authored/AuthoredParameters.h>
#include <core/metadata/DataSchema.h>
#include <logic/steps/LogicStepDesc.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct LogicExitRows;
struct LogicGraphDesc;

// A graph as whoever runs it sees it: an entity, or several, for each slot, and what may be set.
struct LogicGraphInterface
{
    // A record with a field for each slot.
    DataFieldSchema Slots;
    std::vector<AuthoredParameter> Parameters;
};
[[nodiscard]] LogicGraphInterface LogicGraphInterfaceOf(const LogicGraphDesc& graph);
// The one at a path, or none when nothing can be read there.
using LogicGraphLookup = std::function<std::optional<LogicGraphInterface>(std::string_view)>;

// Where a step stands: what it may read and lead to.
struct LogicStepPlace
{
    // What could be read before any step ran.
    const AuthoringNames& Names;
    // Every step of its flows, itself among them, as they read now.
    std::span<const LogicStepDesc> Steps;
    std::string Key;
    const LogicExitRows& Exits;
    std::span<const std::string> States{};
    const LogicGraphLookup* Graphs = nullptr;
    // It is held by the state itself, so it is no step of a flow.
    bool Holding = false;
    // How many of the steps, the last of them, are.
    std::size_t StateHolds = 0;

    [[nodiscard]] std::span<const LogicStepDesc> FlowSteps() const { return Steps.first(Steps.size() - StateHolds); }
};

// `names`, with what the step `key` of `steps` can read of the others' answers.
[[nodiscard]] AuthoringNames NamesWithAnswersAt(const AuthoringNames& names, std::span<const LogicStepDesc> steps,
                                                std::string_view key);
// `names`, with one more answer to read.
[[nodiscard]] AuthoringNames NamesWithAnswer(const AuthoringNames& names, std::string name, DataFieldSchema field);
