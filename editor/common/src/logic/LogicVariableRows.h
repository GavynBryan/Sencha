#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <span>
#include <string_view>

struct DataAssetTypeRegistration;

// What a graph's variable keeps, as properties: what its kind takes, and what it starts as. The kind itself is
// a row of the graph's schema, and set here for what goes with it.

struct LogicVariableChoices
{
    // What can be read before anything has run.
    const AuthoringNames& AtStart;
    std::span<const DataAssetTypeRegistration> DataTypes;
};

// None while its kind cannot be read.
[[nodiscard]] std::optional<DataFieldSchema> LogicVariableFieldOf(const JsonValue& variable);

// Rows under `card`, keyed by the members they set.
void AppendLogicVariableRows(const JsonValue& variable, const LogicVariableChoices& choices, PropertyNode& card);
// False when refused, whatever `variable` then holds.
[[nodiscard]] bool SetLogicVariable(JsonValue& variable, const LogicVariableChoices& choices, std::string_view key,
                                    std::string_view value);
