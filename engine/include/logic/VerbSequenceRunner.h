#pragma once

#include <authored/AuthoredEvaluator.h>
#include <authored/VerbDispatcher.h>
#include <logic/VerbSequence.h>

#include <cstdint>
#include <span>
#include <vector>

class AuthoredQueryDispatcher;
class GameplayTagRegistry;
class World;

// One run's World and producer: the values its ports hold now, and the
// provenance every command it invokes carries.
struct SequenceRun
{
    const World& Entities;
    VerbDispatcher& Verbs;
    const AuthoredQueryDispatcher* Queries = nullptr;
    const GameplayTagRegistry* Tags = nullptr;
    std::span<const AuthoredValue> Ports;
    VerbInvocationSource Source;
};

struct SequenceOutcome
{
    // Every condition held, so the commands ran.
    bool Held = false;
    std::uint32_t Invoked = 0;
    std::uint32_t Failed = 0;
    // A failed command whose policy is Stop ended the run.
    bool Stopped = false;
    // The first failed command's answer, Accepted when none failed.
    VerbAdmission FirstFailure = VerbAdmission::Accepted;
    std::uint16_t FirstFailureDetail = 0;
    // Its index among the sequence's commands.
    std::uint32_t FirstFailedCommand = 0;
};

// Owner-thread. Holds scratch so a warmed run allocates nothing for its inputs.
class VerbSequenceRunner
{
public:
    [[nodiscard]] bool Holds(const CompiledVerbSequence& sequence, const SequenceRun& run);

    // Conditions, then every command in authored order. A failed command is one
    // the dispatcher did not accept, one whose value could not be read, or one
    // that never compiled; its policy decides whether the rest still run.
    SequenceOutcome Run(const CompiledVerbSequence& sequence, const SequenceRun& run);

private:
    [[nodiscard]] VerbAnswer Invoke(const CompiledSequenceCommand& command, const AuthoredReadContext& context,
                                    const SequenceRun& run);

    AuthoredEvaluator Evaluator;
    // What the commands named, for the run under way: absent until a command answers.
    std::vector<AuthoredValue> Results;
};
