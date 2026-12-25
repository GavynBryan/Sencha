#pragma once

#include "logic/LogicGraphEdits.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// What a graph's map calls its boxes and arrows: an element by its keys, "$.data.states{fight}.steps{lunge}", so
// that it is the same one when others come and go before it, and an arrow from one of its outlets by that and
// the outlet, "$.data.states{fight}.steps{lunge}#then". One that its key does not tell is called by its place.

struct LogicMapPart
{
    LogicGraphElement Element;
    // Empty for the element itself.
    std::string Outlet = {};
};

// Where the arrows that end a graph lead. It is nothing in the document.
inline constexpr std::string_view kLogicMapEnd = "end";

[[nodiscard]] std::string LogicMapKey(const JsonValue& data, const LogicGraphElement& element,
                                      std::string_view outlet = {});
// None for a key of nothing `data` has, and for the end.
[[nodiscard]] std::optional<LogicMapPart> ParseLogicMapKey(const JsonValue& data, std::string_view key);
// The element of `now` that was `element` in `before`, whether it was moved or given another key. None once
// it is gone.
[[nodiscard]] std::optional<LogicGraphElement> FollowLogicGraphElement(const JsonValue& before, const JsonValue& now,
                                                                      const LogicGraphElement& element);
