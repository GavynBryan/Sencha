#pragma once

#include <authored/AuthoredDescReading.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <string_view>

// The kinds of value a variable may keep, by the names an author writes. "choice" lists
// its `choices`, and "asset" and "data" say what `of`.

inline constexpr std::string_view kLogicChoiceVariable = "choice";
inline constexpr std::string_view kLogicAssetVariable = "asset";
inline constexpr std::string_view kLogicDataVariable = "data";

// The `type` member, with a choice for each kind.
[[nodiscard]] DataFieldSchema LogicVariableTypeField();

// Reads `type`, `choices` and `of` into the field the variable is.
bool ReadLogicVariableType(const JsonValue& authored, std::string_view where, DataFieldSchema& out,
                           const AuthoredDescReading& reading);
