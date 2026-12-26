#pragma once

#include "workspaces/TreeOutline.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct AuthoringNames;

// An ability's elements as an outline, keyed by element key: its conditions,
// locals and costs, then each phase with its ops and transitions under it. A
// group's key starts with kAbilityGroupKey and is opened rather than chosen.
inline constexpr std::string_view kAbilityGroupKey = "group:";
[[nodiscard]] std::vector<OutlineNode> AbilityElementNodes(const JsonValue& data, const AuthoringNames& names,
                                                            std::string_view selected);
