#pragma once

#include "logic/LogicGraphEdits.h"

#include <optional>
#include <string>
#include <string_view>

// Keys of a graph's sheet: paths into its data, and below an element whatever its own rows are keyed by,
// "$.data.states[1].steps[2].arguments.speed.value".

struct LogicGraphKey
{
    LogicGraphElement Element;
    // What of the element, empty for the whole of it.
    std::string_view Rest;
};

// None for a key of no element.
[[nodiscard]] std::optional<LogicGraphKey> ParseLogicGraphKey(std::string_view key);

struct LogicGraphListKey
{
    std::string_view List;
    std::size_t State = 0;
};
// The list a key ends at, "$.data.states[1].steps"; none for any other.
[[nodiscard]] std::optional<LogicGraphListKey> ParseLogicGraphListKey(std::string_view key);

[[nodiscard]] std::string LogicGraphElementKey(const LogicGraphElement& element);
