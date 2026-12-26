#pragma once

#include "logic/LogicStepPlace.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepDesc.h>
#include <logic/steps/LogicStepReader.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// A list of commands as properties: steps in a line, each keyed "k<n>" within it, and lists of their own
// where one leads another way: "k0.on_refused.full.k1.verb".

struct LogicCommandList
{
    const AuthoringNames& Names;
    // Every step the outermost list becomes, LogicCommandSteps.
    std::span<const LogicStepDesc> Steps;
    // What its commands are called among them.
    std::string Name{ kLogicCommandList };
};

// `commands` may be null.
[[nodiscard]] std::vector<LogicStepDesc> LogicCommandSteps(const JsonValue* commands);

// A row for each, keyed "<prefix>k<n>", and on `into` the verb that adds one.
void AppendCommandRows(const std::string& prefix, const JsonValue* commands, const LogicCommandList& list,
                       PropertyNode& into);
// False when refused, whatever `commands`, a list, then holds.
[[nodiscard]] bool SetCommandValue(JsonValue& commands, const LogicCommandList& list, std::string_view key,
                                   std::string_view value);
// "add", with the verb or the kind of step chosen, at the list itself for an empty key; else "remove", a move,
// or whatever the command's own rows offer.
[[nodiscard]] bool ActOnCommands(JsonValue& commands, const LogicCommandList& list, std::string_view key,
                                 std::string_view verb, std::string_view choice);
