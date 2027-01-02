#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <string>

// An ability's conditions and ops as a person reads them, on vocabulary/AuthoredWords.h. `data` is the ability's.

[[nodiscard]] std::string AbilityConditionWords(const JsonValue& data, const JsonValue& condition,
                                                const AuthoringNames& names);
[[nodiscard]] std::string AbilityOpWords(const JsonValue& data, const JsonValue& op, const AuthoringNames& names);
// Where a cue that names no place is given: "At each of Near".
[[nodiscard]] std::string AbilityUnplacedCueWords(const JsonValue& data, const JsonValue& cue,
                                                  const AuthoringNames& names);
