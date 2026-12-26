#pragma once

#include <logic/graph/LogicGraphSnapshot.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Which of its list an instance of a frame is for, at each frame around it, outermost first.
[[nodiscard]] std::vector<std::uint16_t> LogicListPlaces(const CompiledLogicSteps& table, std::uint16_t frame,
                                                         std::uint16_t instance);
// The same as people count them: " #2" for each, or nothing outside a list.
[[nodiscard]] std::string LogicListPlacesText(const CompiledLogicSteps& table, std::uint16_t frame, std::uint16_t instance);
// The inverse; nothing when the frame has no such place.
[[nodiscard]] std::optional<std::uint16_t> LogicInstanceAt(const CompiledLogicSteps& table, std::uint16_t frame,
                                                           std::span<const std::uint16_t> at);

// The step at `key`, when it resolved; kNoLogicStep otherwise.
[[nodiscard]] std::uint16_t FindLogicStepAt(const CompiledLogicSteps& table, std::string_view key);
