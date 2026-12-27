#pragma once

#include <string>
#include <string_view>

// An element of a graph's data by its keys: "$.data.states{fight}.steps{lunge}". `state` is empty for one of the
// graph's own lists.
[[nodiscard]] std::string LogicKeyPath(std::string_view state, std::string_view list, std::string_view key);
