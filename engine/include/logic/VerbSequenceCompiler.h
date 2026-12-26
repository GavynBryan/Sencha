#pragma once

#include <logic/VerbSequence.h>
#include <logic/steps/LogicStepCompiler.h>

#include <span>
#include <string>
#include <vector>

// What a sequence resolves against: what its steps do, and the ports its producer offers.
struct VerbSequenceEnvironment
{
    LogicStepEnvironment Steps;
    std::span<const SequencePort> Ports;
};

// What a sequence reads by name, in the order of its inputs: each port, then each slot of its own entity.
[[nodiscard]] std::vector<AuthoredName> VerbSequenceNames(std::span<const SequencePort> ports,
                                                          std::span<const std::string> slots);

// Compiles every element it can; one that does not resolve stays, unresolved
// and reported: such a condition never holds, such a command fails when reached.
void CompileVerbSequence(const VerbSequenceDesc& desc,
                         const VerbSequenceEnvironment& environment,
                         CompiledVerbSequence& out,
                         std::vector<std::string>& diagnostics);
