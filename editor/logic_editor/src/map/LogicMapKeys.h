#pragma once

#include "logic/LogicGraphEdits.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// What a graph's map calls its boxes and arrows: an element by its path, "$.data.states[1].steps[2]", and an
// arrow from one of its outlets by that and the outlet, "$.data.states[1].steps[2]#then".

struct LogicMapPart
{
    LogicGraphElement Element;
    // Empty for the element itself.
    std::string Outlet = {};
};

// Where the arrows that end a graph lead. It is nothing in the document.
inline constexpr std::string_view kLogicMapEnd = "end";

[[nodiscard]] std::string LogicMapKey(const LogicGraphElement& element, std::string_view outlet = {});
// None for a key of nothing `data` has, and for the end.
[[nodiscard]] std::optional<LogicMapPart> ParseLogicMapKey(const JsonValue& data, std::string_view key);
