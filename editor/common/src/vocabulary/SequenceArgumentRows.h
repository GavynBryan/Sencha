#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/SequenceReadings.h"
#include "vocabulary/VerbSequenceVocabulary.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The values a sequence gives a verb, a query or a comparison, as properties, and
// the edits to them. Keys are listed in docs/gameplay/responses.md, "Inspector keys".

// What a value may be read from where it stands, besides a constant or a placed entity.
struct SequenceValueSources
{
    const VerbSequenceVocabulary& Vocabulary;
    std::span<const NamedSequenceResult> Results = {};
    // It is compared with a value of the field's kind, so any number does for a number.
    bool ForComparison = false;
};

[[nodiscard]] std::vector<std::string_view> SequencePortsOfKind(std::span<const SequencePort> ports, DataFieldKind kind);
// The port a new value starts at: `preferred` when it fits, else the first that does.
[[nodiscard]] std::string_view StartingPortOf(std::span<const std::string_view> fitting, std::string_view preferred);
// A choice that still shows a `current` that is no longer among its options.
[[nodiscard]] PropertyNode SequenceChoice(std::string key, std::string label, std::vector<std::string_view> options,
                                          std::string_view current, std::string tooltip = {});

[[nodiscard]] PropertyNode SequenceValueRow(const std::string& key, const DataFieldSchema& field,
                                            const JsonValue* value, const SequenceValueSources& sources);
// `current` with one part of it set: "source", "value", "frame", or "arg.<name>.<part>" of the query it asks.
// Null for one no longer given, none when refused.
[[nodiscard]] std::optional<JsonValue> EditedSequenceValue(const DataFieldSchema& field, const JsonValue* current,
                                                           std::string_view part, std::string_view value,
                                                           const SequenceValueSources& sources);

// A row for each argument `contract` declares, keyed "<prefix>.arg.<name>".
void AppendArgumentRows(const std::string& prefix, const DataFieldSchema& contract, const JsonValue* arguments,
                        const SequenceValueSources& sources, PropertyNode& into);
// Sets "<name>.<part>" among the "arguments" of `call`: a command, a condition or a value that asks a query.
// False when refused.
[[nodiscard]] bool SetSequenceArgument(JsonValue& call, const DataFieldSchema& contract, std::string_view key,
                                       std::string_view value, const SequenceValueSources& sources);
// What a new value starts at: an entity from a port that can be one, else the kind's own default. None for an
// entity no port can give.
[[nodiscard]] std::optional<JsonValue> StartingSequenceValue(const DataFieldSchema& field,
                                                             const VerbSequenceVocabulary& vocabulary);
// What a new call is given for each argument it requires.
[[nodiscard]] JsonValue StartingArguments(const DataFieldSchema& contract, const VerbSequenceVocabulary& vocabulary);
// `value` in place of `current`, turned and scaled as that was.
[[nodiscard]] JsonValue WithModifiersOf(const JsonValue& current, JsonValue value);
// `reading` as it is first written: a query with what it requires.
[[nodiscard]] JsonValue StartingReading(const SequenceReading& reading, const VerbSequenceVocabulary& vocabulary);
