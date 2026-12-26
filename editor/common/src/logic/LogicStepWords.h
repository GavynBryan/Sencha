#pragma once

#include "vocabulary/AuthoredWords.h"

#include <core/json/JsonValue.h>

#include <string>

// "Launch crate along 0, 1, 0": a step of a graph or a response as a sentence, from its kind's own phrase.
[[nodiscard]] std::string LogicStepSentence(const JsonValue& step, const AuthoredWording& wording);
// When a state's exit is taken.
[[nodiscard]] std::string LogicStateExitSentence(const JsonValue& exit, const AuthoredWording& wording);
