#pragma once

#include "vocabulary/AuthoringNames.h"

#include <logic/selection/SelectionTable.h>

#include <string>

class GameplayTagRegistry;

// What a decision's question asks, as a person would say it: "the agent's target is within 8 m".
[[nodiscard]] std::string WordsForQuestion(const AuthoringNames& names, const GameplayTagRegistry* tags,
                                           const SelectionQuestion& question);
