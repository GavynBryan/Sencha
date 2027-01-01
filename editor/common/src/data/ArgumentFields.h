#pragma once

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <string_view>

class MeasuredNames;

// A rule's "arguments" are its question's, so its own schema leaves them open. These answer a schema that
// describes them, for one value: another rule in the same list may ask something else.

inline constexpr std::string_view kArgumentsKey = "arguments";

// `record`, which lays `value` out, with the arguments of what it asks described. Nothing for one that asks
// nothing, or nothing that is known.
[[nodiscard]] std::optional<DataFieldSchema> WithArgumentFields(const DataFieldSchema& record, const JsonValue& value,
                                                 const MeasuredNames& names);
// `root` with the arguments of every rule `path` goes through described, as `data` has them.
[[nodiscard]] DataFieldSchema WithArgumentFieldsAlong(const DataFieldSchema& root, const JsonValue& data,
                                                      std::string_view path, const MeasuredNames& names);
