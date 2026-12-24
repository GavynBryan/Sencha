#pragma once

#include <authored/AuthoredCondition.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct LogicStepKind;

inline constexpr std::uint16_t kNoLogicStep = 0xFFFF;

// One step as one World compiled it.
struct CompiledLogicStep
{
    std::string Key;
    std::string About;
    const LogicStepKind* Kind = nullptr;
    // The kind's own form; null when the step did not resolve, and it then fails when it is reached.
    std::shared_ptr<const void> Body;
    // In its description's order; kNoLogicStep ends the flow.
    std::vector<std::uint16_t> Exits;
    // Where what it answers is kept, or nowhere.
    std::uint16_t Result = kNoAuthoredInput;
    bool StopsOnFailure = false;
};

// Steps in one flat table, with the conditions they ask. Every value they read or
// write by name is an input: the producer's own first, then what steps answered.
struct CompiledLogicSteps
{
    std::vector<CompiledLogicStep> Steps;
    std::vector<CompiledAuthoredCondition> Conditions;
    std::uint16_t Inputs = 0;
    // How many choices keep their place.
    std::uint16_t Choices = 0;
};
