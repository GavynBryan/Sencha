#pragma once

#include <authored/AuthoredEvaluator.h>
#include <logic/steps/CompiledLogicSteps.h>

#include <cstdint>
#include <span>
#include <vector>

class AuthoredEventDispatcher;

// The inputs of a table of steps while it runs. A step writes what it answers, and
// the variables content sets, where later steps read them.
class LogicStepMemory : public AuthoredInputs
{
public:
    // Null for an input the producer owns.
    [[nodiscard]] virtual AuthoredValue* Writable(std::uint16_t input) = 0;

protected:
    ~LogicStepMemory() = default;
};

// One bit each in LogicChoicePlace::Taken.
inline constexpr std::uint32_t kMostLogicOptions = 32;

// Where a choice is among its options.
struct LogicChoicePlace
{
    // In order: the option after the last one taken.
    std::uint32_t Next = 0;
    // Shuffled: one bit for each option taken this time round.
    std::uint32_t Taken = 0;
};

// The choices one running table keeps. Draws are a function of the seed and how many came before.
struct LogicChoices
{
    std::uint64_t Seed = 0;
    std::uint32_t Drawn = 0;
    std::vector<LogicChoicePlace> Places;

    // From 0 up to but not including 1.
    [[nodiscard]] float Draw();
};

// One step as it ran.
struct LogicStepRan
{
    std::uint16_t Step = kNoLogicStep;
    std::uint16_t Exit = 0;
    bool Failed = false;
    VerbAnswer Answer{};
    VerbId Verb{};
};

// Which of the conditions a step asked settled it, where they did not all say yes.
struct LogicConditionSettled
{
    std::uint16_t Step = kNoLogicStep;
    // The exit they are for, or 0 when they are the step's own.
    std::uint16_t Exit = 0;
    std::uint16_t Condition = 0;
    // Its place in the list, for one with no name.
    std::uint16_t Place = 0;
    ConditionAnswer Answer = ConditionAnswer::Yes;
};

// What the steps of one flow run with.
struct LogicStepRun
{
    const CompiledLogicSteps& Table;
    AuthoredEvaluator& Evaluator;
    AuthoredReadContext Read;
    LogicStepMemory& Memory;
    VerbDispatcher& Verbs;
    AuthoredEventDispatcher* Events = nullptr;
    VerbInvocationSource Source{};
    // Only where a step that chooses may be.
    LogicChoices* Choices = nullptr;
    // Appended to, for whoever keeps a history.
    std::vector<LogicStepRan>* Ran = nullptr;
    std::vector<LogicConditionSettled>* Settled = nullptr;
    // The step that is running.
    std::uint16_t At = kNoLogicStep;

    // What `conditions` come to for the running step, or for one of its exits.
    [[nodiscard]] ConditionAnswer Ask(std::span<const std::uint16_t> conditions, std::uint16_t exit = 0);
};

enum class LogicFlowEnd : std::uint8_t
{
    Finished,
    // It has come to a step for whoever keeps the flow to carry out.
    NeedsKeeping,
    // `Step` ran, and something held until it had ended is to be let go before `Next` runs.
    EndsHolds,
    GoesToState,
    EndsGraph,
};

struct LogicFlowOutcome
{
    LogicFlowEnd End = LogicFlowEnd::Finished;
    // The last step it came to.
    std::uint16_t Step = kNoLogicStep;
    std::uint16_t State = 0;
    std::uint16_t Next = kNoLogicStep;
    std::uint32_t Done = 0;
    std::uint32_t Failed = 0;
    // A failure ended it.
    bool Stopped = false;
    // The first failure, when any.
    VerbAnswer FirstFailure{};
    VerbId FirstFailedVerb{};
    std::uint16_t FirstFailedStep = kNoLogicStep;
};

// Runs steps from `first` until the flow ends or one needs the flow kept. A failed step goes
// to the exit it has for that failure, or on, or stops the flow, as it is authored.
// Whoever made the table has made sure it cannot come round without waiting.
[[nodiscard]] LogicFlowOutcome RunLogicFlow(std::uint16_t first, LogicStepRun& run);
