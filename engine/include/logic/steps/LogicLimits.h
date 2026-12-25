#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What a table of steps holds at most, whoever's steps they are: the steps, what is kept
// under a name, and conditions with their parts. docs/gameplay/logic-graphs.md, "Limits".
inline constexpr std::size_t kMostTableSteps = 4096;
inline constexpr std::size_t kMostLogicValues = 4096;
inline constexpr std::size_t kMostLogicConditions = 8192;

struct LogicLimit
{
    std::string_view What;
    std::size_t Has = 0;
    std::size_t Most = 0;
};

// False once it has reported each one passed.
bool CheckLogicLimits(std::span<const LogicLimit> limits, std::vector<std::string>& errors);
