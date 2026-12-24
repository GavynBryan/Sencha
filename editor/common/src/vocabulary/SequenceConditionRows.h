#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/VerbSequenceVocabulary.h"

#include <core/json/JsonValue.h>

#include <string_view>

// The conditions of a sequence as properties, and the edits to them. A condition
// within another is keyed within it, "c0.c1.tag"; keys are listed in
// docs/gameplay/responses.md, "Inspector keys".

// `conditions` may be null or no list, which is none.
[[nodiscard]] PropertyNode ConditionListRow(const JsonValue* conditions, const VerbSequenceVocabulary& vocabulary);
// False when refused, whatever `conditions` then holds.
[[nodiscard]] bool SetConditionValue(JsonValue& conditions, const VerbSequenceVocabulary& vocabulary,
                                     std::string_view key, std::string_view value);
// "add", "remove" or a move, at the condition `key` names, or at the list itself for an empty one.
[[nodiscard]] bool ActOnConditions(JsonValue& conditions, const VerbSequenceVocabulary& vocabulary,
                                   std::string_view key, std::string_view verb, std::string_view choice);
