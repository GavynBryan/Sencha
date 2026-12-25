#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <string>
#include <string_view>

// A list of conditions as properties, and the edits to them. A condition within another is keyed within it,
// "c0.c1.tag"; keys are listed in docs/gameplay/authored-api.md, "Inspector keys".

struct ConditionListPlace
{
    std::string Key;
    // Put before each condition's own key.
    std::string Within;
    std::string Label;
    std::string Tooltip;
};

// `conditions` may be null or one condition alone, which is a list of it.
[[nodiscard]] PropertyNode AuthoredConditionListRow(const ConditionListPlace& place, const JsonValue* conditions,
                                                    const AuthoringNames& names);
// The list `owner` has under `member`, made one if it is not.
[[nodiscard]] JsonValue& ConditionListIn(JsonValue& owner, std::string_view member);
// `conditions` may be one condition alone, and stays so. False when refused, whatever it then holds.
[[nodiscard]] bool SetAuthoredCondition(JsonValue& conditions, const AuthoringNames& names, std::string_view key,
                                        std::string_view value);
// "add", "remove" or a move, at the condition `key` names, or at the list itself for an empty one.
[[nodiscard]] bool ActOnAuthoredConditions(JsonValue& conditions, const AuthoringNames& names, std::string_view key,
                                           std::string_view verb, std::string_view choice);
