#pragma once

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepMember.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A way on from a step, as the members of its kind declare it.
struct LogicOutlet
{
    // Where it is written: "then", "on_refused.full", "options.1.do", "all_of.2".
    std::string Key;
    std::string Label;
    // The step it leads to; empty when none is written.
    std::string To;
    // The member it is in, and the member of an element where that lists several.
    const LogicStepMember* Member = nullptr;
    const LogicStepMember* OfElement = nullptr;
    // Which element it is of. One past the last is a branch or an option yet to be added.
    std::optional<std::size_t> Index = {};
};

// Those of its own members in their order, then the step after it. None for one a flow ends at.
[[nodiscard]] std::vector<LogicOutlet> LogicOutletsOf(const JsonValue& step);

// Leads the outlet to the step `to`, or nowhere when that is empty: a branch or an option that has to lead
// somewhere then goes, and a step that has to is found wrong by its reader. False for no outlet of the step.
[[nodiscard]] bool LeadLogicOutlet(JsonValue& step, std::string_view outlet, std::string_view to);
