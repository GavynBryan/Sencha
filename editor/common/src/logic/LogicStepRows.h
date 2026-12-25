#pragma once

#include "logic/LogicStepPlace.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepKind.h>

#include <string>
#include <string_view>
#include <vector>

// One step of authored logic as properties, in a graph or a list of commands: what it does, what that takes,
// and where it leads. Keys are listed in docs/gameplay/logic-graphs.md, "Inspector keys".

// What it does, for a heading: "Launch", "Wait for an event".
[[nodiscard]] std::string LogicStepTitle(const JsonValue& step, const AuthoringNames& names);
// The kinds of step that may stand where `place` is, in the order they are offered.
[[nodiscard]] std::vector<const LogicStepKind*> LogicStepKindsAt(const LogicStepPlace& place);

// Rows keyed "<key>.<member>".
void AppendLogicStepRows(const std::string& key, const JsonValue& step, const LogicStepPlace& place, PropertyNode& into);
// False when refused, whatever `step` then holds.
[[nodiscard]] bool SetLogicStepValue(JsonValue& step, const LogicStepPlace& place, std::string_view key,
                                     std::string_view value);
[[nodiscard]] bool ActOnLogicStep(JsonValue& step, const LogicStepPlace& place, std::string_view key,
                                  std::string_view verb, std::string_view choice);
// Makes `step` one of `kind`, with what it cannot go without.
void StartLogicStep(JsonValue& step, const LogicStepKind& kind, const LogicStepPlace& place);
