#pragma once

#include <ecs/EntityId.h>

#include <optional>
#include <string>
#include <string_view>

// Formats and parses "index:generation" entity identifiers without pulling <string> into EntityId.h.
void AppendEntityText(std::string& out, EntityId entity);
[[nodiscard]] std::optional<EntityId> ParseEntityText(std::string_view text);
