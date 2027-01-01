#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

// Authored values as properties, and the edits to them, wherever they are written: what a verb, a query, an
// event or a graph is given, and what a condition compares. Keys are listed in docs/gameplay/authored-api.md,
// "Inspector keys".

// What a value is for, and what it may be read from there.
struct AuthoredValueUse
{
    const DataFieldSchema& Field;
    const AuthoringNames& Names;
    // It is compared with a value of the field's kind, so any number does for a number.
    bool Compared = false;
};

[[nodiscard]] PropertyNode AuthoredValueRow(const std::string& key, const AuthoredValueUse& use,
                                            const JsonValue* value);
// `current` with one part of it set: "source", "value", "frame", or "arguments.<name>.<part>" of the query it
// asks. Null for one no longer given, none when refused.
[[nodiscard]] std::optional<JsonValue> EditedAuthoredValue(const AuthoredValueUse& use, const JsonValue* current,
                                                           std::string_view part, std::string_view value);

// A constant of the field's kind alone, where nothing else can stand.
[[nodiscard]] PropertyNode AuthoredConstantRow(const std::string& key, std::string label, const DataFieldSchema& field,
                                               const JsonValue& value);

// A row for each field of `contract`, keyed "<key>.<field>".
void AppendAuthoredFieldRows(const std::string& key, const DataFieldSchema& contract, const JsonValue* values,
                             const AuthoringNames& names, PropertyNode& into);
// Sets "<field>.<part>" of `values`, an object. False when refused.
[[nodiscard]] bool SetAuthoredFieldIn(JsonValue& values, const DataFieldSchema& contract, std::string_view key,
                                      std::string_view value, const AuthoringNames& names);
// The same, of the values `owner` has under `member`.
[[nodiscard]] bool SetAuthoredField(JsonValue& owner, std::string_view member, const DataFieldSchema& contract,
                                    std::string_view key, std::string_view value, const AuthoringNames& names);

// What a new value starts at: an entity from something that can be one, else the kind's own default. None for
// an entity nothing can give.
[[nodiscard]] std::optional<JsonValue> StartingAuthoredValue(const DataFieldSchema& field, const AuthoringNames& names);
// What each field `contract` requires starts at.
[[nodiscard]] JsonValue StartingAuthoredFields(const DataFieldSchema& contract, const AuthoringNames& names);
// `readable` as it is first written: a query with what it requires.
[[nodiscard]] JsonValue StartingReading(const ReadableValue& readable, const AuthoringNames& names);
// The one of `entities` a new entity starts at.
[[nodiscard]] const ReadableValue* StartingEntity(std::span<const ReadableValue> entities, const AuthoringNames& names);
// `value` in place of `current`, turned and scaled as that was.
[[nodiscard]] JsonValue WithModifiersOf(const JsonValue& current, JsonValue value);
