#pragma once

#include "logic/LogicGraphOutline.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Changes to a graph's document that reach past what they are made to: what goes by a key is named by it
// elsewhere. `data` is the document's "data" object, and nothing in it changes when one is refused.

// One element of a graph's lists: "states", "slots", "variables" or "parameters", or a state's own.
struct LogicGraphElement
{
    std::string_view List;
    std::size_t Index = 0;
    // The state whose list it is, for a list of a state's.
    std::size_t State = 0;
};

[[nodiscard]] bool IsLogicStateList(std::string_view list);
[[nodiscard]] JsonValue* FindLogicGraphElement(JsonValue& data, const LogicGraphElement& element);
[[nodiscard]] const JsonValue* FindLogicGraphElement(const JsonValue& data, const LogicGraphElement& element);

// Gives it `key`, and everything that names it too. False for a key that is empty or taken.
[[nodiscard]] bool RenameLogicGraphElement(JsonValue& data, const LogicGraphElement& element, std::string_view key);
// Whether another step of its state answers by that name already.
[[nodiscard]] bool IsLogicAnswerTaken(const JsonValue& data, const LogicGraphElement& element, std::string_view name);
// `element` gives its answer another name than `before`: what read it goes on reading it.
void FollowLogicAnswer(JsonValue& data, const LogicGraphElement& element, std::string_view before);

// Adds one to the end of `list`, a list of `state`'s where it is one: a state with somewhere to begin, a
// number for a variable or a setting, a way out for a state. For a step or a hold, `choice` says which.
[[nodiscard]] bool AddLogicGraphElement(JsonValue& data, std::string_view list, std::size_t state,
                                        std::string_view choice, const LogicGraphOutline& outline);
// Adds a step where an outlet of another leads (LogicOutlets.h), between it and the step it led to: by its
// wires, and last in the list, where a graph that inherits the others states nothing but it.
[[nodiscard]] bool AddLogicStepAt(JsonValue& data, const LogicGraphElement& step, std::string_view outlet,
                                  std::string_view choice, const LogicGraphOutline& outline);
// Leads a state's exit to another, or ends the graph there when `state` is empty.
void LeadLogicStateExit(JsonValue& exit, std::string_view state);
// A copy under a key of its own, which it answers: last in its list, or just after the original for an exit,
// since those are asked in order.
[[nodiscard]] std::optional<LogicGraphElement> DuplicateLogicGraphElement(JsonValue& data,
                                                                          const LogicGraphElement& element);
// What led to a step then leads to the one after it.
[[nodiscard]] bool DeleteLogicGraphElement(JsonValue& data, const LogicGraphElement& element);
