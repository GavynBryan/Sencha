#pragma once

#include "logic/LogicStepPlace.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepMember.h>
#include <logic/steps/LogicStepReader.h>

#include <optional>
#include <string>
#include <string_view>

// Where a step leads, as properties. A graph writes the key of the next step, and a list of commands
// writes commands of its own, so each has its rows and edits in one of these.

// Where a graph's step goes on to once it is done, which every kind but the last of a flow has.
inline constexpr LogicStepMember kLogicNextMember{ .Name = "next", .Form = LogicMemberForm::Exit, .Label = "Then" };

struct LogicExitView
{
    const LogicStepPlace& Place;
    std::string Key;
    std::string Label;
    std::string Tooltip;
    // What the step calls it.
    std::string Name;
    // Null when it is left out, and the flow goes on as if it were not there.
    const JsonValue* Written = nullptr;
    // What leaving it out is called.
    std::string_view LeftOut;
};

struct LogicExitRows
{
    LogicStepSpelling Spelling = LogicStepSpelling::Keys;
    void (*Append)(const LogicExitView& exit, PropertyNode& into) = nullptr;
    // What is written once `part` of it is set, or a verb is done to it. Null when it is then left out, and
    // none when refused.
    std::optional<JsonValue> (*Edited)(const LogicExitView& exit, std::string_view part, std::string_view value) = nullptr;
    std::optional<JsonValue> (*Acted)(const LogicExitView& exit, std::string_view part, std::string_view verb,
                                      std::string_view choice) = nullptr;
};

// A choice of the steps it can lead to.
extern const LogicExitRows kExitsToSteps;
// A list of commands, LogicCommandRows.h.
extern const LogicExitRows kExitsHoldingCommands;
