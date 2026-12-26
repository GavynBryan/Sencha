#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// An authored verb sequence as properties: conditions, then commands. Each edit makes a new sequence. Pure
// over JSON, so any holder of a sequence edits it alike; keys are listed in docs/gameplay/authored-api.md,
// "Inspector keys".
[[nodiscard]] std::vector<PropertyNode> VerbSequenceRows(const JsonValue& sequence, const AuthoringNames& names,
                                                         std::span<const std::string> problems);

// The sequence with `key` set to `value`; none when the row takes no such value.
[[nodiscard]] std::optional<JsonValue> SetVerbSequenceValue(const JsonValue& sequence, const AuthoringNames& names,
                                                            std::string_view key, std::string_view value);

// The sequence after a list verb: "add" (with the verb, step or condition chosen), "remove", or a move
// (kMoveEarlierVerb, kMoveLaterVerb).
[[nodiscard]] std::optional<JsonValue> ActOnVerbSequence(const JsonValue& sequence, const AuthoringNames& names,
                                                         std::string_view key, std::string_view verb,
                                                         std::string_view choice);
