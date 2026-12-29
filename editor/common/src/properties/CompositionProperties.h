#pragma once

#include "properties/PropertyNode.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Rows for what a file is built from: the one it extends, and a list it includes. Row `<list>[i]` is the i-th
// included file; the one past the last is empty, and choosing for it adds one.

inline constexpr std::string_view kOpenSourceVerb = "open";
inline constexpr std::string_view kDeleteIncludeVerb = "delete";

[[nodiscard]] PropertyNode SourceProperty(std::string key, std::string label, std::string path, std::string tooltip,
                                          AssetType kind = AssetType::Unknown);
[[nodiscard]] PropertyNode IncludeProperty(std::string_view list, std::size_t index, std::string path,
                                           AssetType kind = AssetType::Unknown);
[[nodiscard]] PropertyNode AddIncludeProperty(std::string_view list, std::size_t count, std::string tooltip,
                                              AssetType kind = AssetType::Unknown);

[[nodiscard]] std::string IncludeKey(std::string_view list, std::size_t index);
[[nodiscard]] std::optional<std::size_t> IncludeIndex(std::string_view list, std::string_view key);
