#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/VerbSequenceVocabulary.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// A sequence's "value" condition as properties: a port or a query's answer, and
// what it is compared with. Keys are listed in docs/gameplay/responses.md, "Inspector keys".

void AppendComparedValueRows(const JsonValue& condition, const std::string& key,
                             const VerbSequenceVocabulary& vocabulary, PropertyNode& row);
// `part` is what of the condition its key names. False when refused, whatever `condition` then holds.
[[nodiscard]] bool SetComparedValue(JsonValue& condition, const VerbSequenceVocabulary& vocabulary,
                                    std::string_view part, std::string_view value);
// "add" of the comparison chosen, or "remove" of the one `part` names.
[[nodiscard]] bool ActOnComparedValue(JsonValue& condition, const VerbSequenceVocabulary& vocabulary,
                                      std::string_view part, std::string_view verb, std::string_view choice);
// A new one, on the first value there is to compare; none when there is no such value.
[[nodiscard]] std::optional<JsonValue> StartedComparedValue(const VerbSequenceVocabulary& vocabulary);
