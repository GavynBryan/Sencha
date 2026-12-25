#pragma once

#include <authored/AuthoredCondition.h>

#include <cstdint>
#include <vector>

// What one slot of the graph a step runs is given as the step is reached.
struct CompiledLogicSlotFill
{
    std::uint16_t Input = kNoAuthoredInput;
    CompiledAuthoredValue Value;
};

struct CompiledGraphStep
{
    // Which of the table's graphs it runs.
    std::uint16_t Part = 0;
    std::vector<CompiledLogicSlotFill> Slots;
};
