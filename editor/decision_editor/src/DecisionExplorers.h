#pragma once

#include "workspaces/TreeOutline.h"

#include <core/json/JsonValue.h>

#include <span>
#include <string>
#include <vector>

// A profile's states, each over its exits, then the exits every state has, by their paths (DecisionParts.h).
[[nodiscard]] std::vector<OutlineNode> DecisionPartNodes(const JsonValue& data, std::span<const std::string> selected);
