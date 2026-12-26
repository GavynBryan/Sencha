#pragma once

#include <authored/AuthoredValueCompiler.h>
#include <logic/steps/LogicStepCompiler.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// What the steps of one block answer, and which steps come after each answer and can read it.
class LogicStepResults
{
public:
    explicit LogicStepResults(const LogicStepBlock& block);

    // Keeps what `step` answers in `input`. False when an earlier step uses the name.
    bool Add(std::size_t step, DataFieldSchema field, std::uint16_t input);

    // What the block was given, then every answer.
    [[nodiscard]] std::span<const AuthoredName> All() const { return Names; }
    // One flag for each of them.
    [[nodiscard]] std::vector<bool> ReadableAt(std::size_t step) const;

private:
    std::span<const LogicStepDesc> Steps;
    std::vector<AuthoredName> Names;
    std::size_t GivenCount;
    std::vector<std::vector<std::size_t>> Next;
    std::vector<std::vector<bool>> After;
};

// What `step` of `block` can read, for an editor to offer.
[[nodiscard]] std::vector<AuthoredName> NamesReadableAtStep(const LogicStepBlock& block,
                                                            const LogicStepEnvironment& environment, std::size_t step);
