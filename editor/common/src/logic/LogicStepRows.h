#pragma once

#include "logic/LogicStepPlace.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepKind.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// One step of authored logic as properties, in a graph or a list of commands: what it does, what that takes,
// and where it leads. Keys are listed in docs/gameplay/logic-graphs.md, "Inspector keys".

// What it does, for a heading: "Launch", "Wait for an event".
[[nodiscard]] std::string LogicStepTitle(const JsonValue& step, const AuthoringNames& names);
// The members one of `kind` is written with there, beside the one that says its kind.
[[nodiscard]] std::vector<LogicStepMember> LogicStepMembersAt(const LogicStepKind& kind, const LogicStepPlace& place);

// The verb that adds a step where `place` is: each thing it can do by what that is called, and each verb it
// can carry out or hold by its name.
[[nodiscard]] PropertyVerb AddLogicStepVerb(std::string id, std::string label, const LogicStepPlace& place);
// A new one of what was chosen there, with what it cannot go without.
[[nodiscard]] std::optional<JsonValue> NewLogicStep(std::string_view choice, const LogicStepPlace& place);

// Rows keyed "<key>.<member>".
void AppendLogicStepRows(const std::string& key, const JsonValue& step, const LogicStepPlace& place, PropertyNode& into);
// False when refused, whatever `step` then holds.
[[nodiscard]] bool SetLogicStepValue(JsonValue& step, const LogicStepPlace& place, std::string_view key,
                                     std::string_view value);
[[nodiscard]] bool ActOnLogicStep(JsonValue& step, const LogicStepPlace& place, std::string_view key,
                                  std::string_view verb, std::string_view choice);
