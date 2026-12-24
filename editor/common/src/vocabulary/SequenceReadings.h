#pragma once

#include "vocabulary/VerbSequenceVocabulary.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// Something a sequence can read where it stands: how it is listed, how it is written, and what kind of value it
// gives. A query's or a result's members are listed after the whole of it, as "<name>: <member>".
struct SequenceReading
{
    std::string Name;
    JsonValue Value;
    DataFieldSchema Field;
};

struct NamedSequenceResult
{
    std::string_view Name;
    const DataFieldSchema* Field = nullptr;
};

[[nodiscard]] std::vector<SequenceReading> PortReadings(const VerbSequenceVocabulary& vocabulary);
// Written without the arguments the query is asked with.
[[nodiscard]] std::vector<SequenceReading> QueryReadings(const VerbSequenceVocabulary& vocabulary);
[[nodiscard]] std::vector<SequenceReading> ResultReadings(std::span<const NamedSequenceResult> results);

// How `value` is listed among them, whether or not it still is.
[[nodiscard]] std::string SequenceReadingName(const JsonValue& value);
[[nodiscard]] std::vector<std::string_view> SequenceReadingNames(std::span<const SequenceReading> readings);
