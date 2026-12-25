#pragma once

#include <authored/AuthoredEvaluator.h>
#include <authored/VerbDispatcher.h>
#include <logic/EntitySlots.h>
#include <logic/VerbSequence.h>
#include <logic/steps/LogicStepRun.h>

#include <span>
#include <vector>

class AuthoredEventDispatcher;
class AuthoredQueryDispatcher;
class GameplayTagRegistry;
class World;

// One run's World and producer: the values its ports hold now, and the
// provenance every command it invokes carries.
struct SequenceRun
{
    const World& Entities;
    VerbDispatcher& Verbs;
    AuthoredEventDispatcher* Events = nullptr;
    const AuthoredQueryDispatcher* Queries = nullptr;
    const GameplayTagRegistry* Tags = nullptr;
    std::span<const AuthoredValue> Ports{};
    std::span<const EntitySlot> Slots{};
    VerbInvocationSource Source{};
};

struct SequenceOutcome
{
    // Every condition held, so the commands ran.
    bool Held = false;
    LogicFlowOutcome Commands;
};

// Owner-thread. Holds scratch so a warmed run allocates nothing for its inputs.
class VerbSequenceRunner
{
public:
    [[nodiscard]] bool Holds(const CompiledVerbSequence& sequence, const SequenceRun& run);

    // Conditions, then its commands from the first.
    SequenceOutcome Run(const CompiledVerbSequence& sequence, const SequenceRun& run);

private:
    AuthoredEvaluator Evaluator;
    // What the commands answered, for the run under way: absent until a command answers.
    std::vector<AuthoredValue> Results;
};
