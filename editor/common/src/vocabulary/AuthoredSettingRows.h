#pragma once

#include "properties/PropertyNode.h"

#include <authored/AuthoredParameters.h>
#include <core/json/JsonValue.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

// What a user of a definition sets its parameters to, `[{"key", "value" or "text"}]`, as properties: one for
// each it declares, empty while it keeps its default, keyed "<key>.<parameter>".

[[nodiscard]] PropertyNode AuthoredSettingsRow(const std::string& key, std::string label, std::string tooltip,
                                               std::span<const AuthoredParameter> declared, const JsonValue* given);
// `given` with one set, or left at its default by an empty value. Null with none left, and none when refused.
[[nodiscard]] std::optional<JsonValue> EditedAuthoredSettings(std::span<const AuthoredParameter> declared,
                                                              const JsonValue* given, std::string_view parameter,
                                                              std::string_view value);
