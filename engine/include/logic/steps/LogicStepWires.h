#pragma once

#include <logic/steps/LogicStepDesc.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// How the steps of one state, or one line of commands, lead to one another.

enum class LogicWires : std::uint8_t
{
    // Where the step's own flow goes on.
    Onward,
    // Where the flows it starts begin.
    Inside,
};

[[nodiscard]] std::optional<std::size_t> FindLogicStep(std::span<const LogicStepDesc> steps, std::string_view key);

[[nodiscard]] std::vector<std::size_t> LogicStepsAfter(std::span<const LogicStepDesc> steps, const LogicStepDesc& from,
                                                       LogicWires wires);
