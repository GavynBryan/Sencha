#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// A "value" condition as properties: anything it can read, and what that is compared with. Keys are listed in
// docs/gameplay/authored-api.md, "Inspector keys".

void AppendComparedValueRows(const JsonValue& condition, const std::string& key, const AuthoringNames& names,
                             PropertyNode& row);
// `part` is what of the condition its key names. False when refused, whatever `condition` then holds.
[[nodiscard]] bool SetComparedValue(JsonValue& condition, const AuthoringNames& names, std::string_view part,
                                    std::string_view value);
// "add" of the comparison chosen, or "remove" of the one `part` names.
[[nodiscard]] bool ActOnComparedValue(JsonValue& condition, const AuthoringNames& names, std::string_view part,
                                      std::string_view verb, std::string_view choice);
// A new one, on the first value there is to compare; none when there is no such value.
[[nodiscard]] std::optional<JsonValue> StartedComparedValue(const AuthoringNames& names);
