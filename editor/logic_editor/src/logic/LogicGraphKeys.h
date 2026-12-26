#pragma once

#include "logic/LogicGraphEdits.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// Keys of a graph's sheet: paths into its data, and below an element whatever its own rows are keyed by,
// "$.data.states[1].steps[2].arguments.speed.value". An element is told by its place, or by its key in a graph
// that inherits: "$.data.states{fight}.steps{lunge}".

struct LogicGraphKey
{
    LogicGraphElement Element;
    // What of the element, empty for the whole of it.
    std::string_view Rest;
};

// None for a key of no element `data` has.
[[nodiscard]] std::optional<LogicGraphKey> ParseLogicGraphKey(const JsonValue& data, std::string_view key);

struct LogicGraphListKey
{
    std::string_view List;
    std::size_t State = 0;
};
// The list a key ends at, "$.data.states[1].steps"; none for any other.
[[nodiscard]] std::optional<LogicGraphListKey> ParseLogicGraphListKey(const JsonValue& data, std::string_view key);

// Its path by places, whichever way it was keyed.
[[nodiscard]] std::string LogicGraphElementPath(const LogicGraphElement& element);
// Its path by keys, as a graph that inherits has it.
[[nodiscard]] std::string LogicGraphElementPathByKey(const JsonValue& data, const LogicGraphElement& element);
