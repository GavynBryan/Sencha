#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <logic/selection/SelectionTable.h>

#include <string>

class GameplayTagRegistry;

// What a decision's question asks, as a person would say it: "the agent's target is within 8 m".
[[nodiscard]] std::string WordsForQuestion(const AuthoringNames& names, const GameplayTagRegistry* tags,
                                           const SelectionQuestion& question);
// What must be true for every rule of a list to hold, from what is written: "the agent sees its target".
[[nodiscard]] std::string WordsForRules(const AuthoringNames& names, const JsonValue* rules);
