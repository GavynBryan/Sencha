#pragma once

#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>
#include <logic/selection/SelectionTable.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

class AuthoredQueryDispatcher;

enum class SelectionStatus : std::uint8_t
{
    Success,
    NoneQualified,
    // Too few entities for the table, or a current option it does not have.
    ContextMissing,
};

enum class SelectionDecision : std::uint8_t
{
    // The best option, or the seeded pick from its band.
    Chosen,
    // The current option, still inside its commitment.
    Committed,
    // The current option, which no other beat by the switch margin.
    WithinMargin,
};

struct SelectionContext
{
    // In the table's entity order; index 0 is the querier.
    std::span<const EntityId> Entities;
    std::optional<std::uint32_t> Current;
    float CurrentSeconds = 0.0f;
    // A bit per option the caller rules out, such as one whose execution has
    // nowhere to go right now.
    std::uint64_t Unavailable = 0;
    // PickFromBand only.
    std::uint64_t Seed = 0;
};

struct SelectionResult
{
    SelectionStatus Status = SelectionStatus::ContextMissing;
    std::uint32_t Option = 0;
    float Score = 0.0f;
    SelectionDecision Decision = SelectionDecision::Chosen;
};

enum class SelectionValueStatus : std::uint8_t
{
    Measured,
    Unmeasured,
    // Skipped once an earlier requirement disqualified the option.
    NotEvaluated,
};

struct SelectionTraceValue
{
    float Value = 0.0f;
    float Output = 0.0f;
    SelectionValueStatus Status = SelectionValueStatus::NotEvaluated;
};

struct SelectionTraceOption
{
    // Nothing asked whether it qualifies.
    bool Weighed = false;
    bool Qualified = false;
    // Ruled out by the caller before any consideration ran.
    bool Unavailable = false;
    // The consideration that disqualified it, when one did.
    std::optional<std::uint32_t> RejectedBy;
    float Score = 0.0f;
    // Into SelectionTrace::Values, one per consideration in authored order, once it is weighed.
    std::uint32_t FirstValue = 0;
};

// One run, as plain owned data. Filling it never changes the result.
struct SelectionTrace
{
    std::vector<SelectionTraceOption> Options;
    std::vector<SelectionTraceValue> Values;
    SelectionResult Result;
};

// What a run has heard of one of its table's questions.
struct SelectionAnswer
{
    bool Asked = false;
    // None when it could not be measured.
    std::optional<float> Value;
};

// Whether an option can be chosen, and how well it scores.
struct SelectionWeight
{
    bool Qualified = false;
    float Score = 0.0f;
};

// Caller-owned and reused, so a steady state allocates nothing.
struct SelectionScratch
{
    AuthoredArguments Arguments;
    AuthoredValue Answer;
    // In the table's question order.
    std::vector<SelectionAnswer> Answers;
    // In the table's option order: none until it is weighed.
    std::vector<std::optional<SelectionWeight>> Weights;
};

enum class SelectionMode : std::uint8_t
{
    Best,
    // A seeded pick among those that score within the band width of the best.
    PickFromBand,
    // The first that qualifies, in the table's order, whatever the scores.
    First,
};

// Consecutive options of a table, and how one of them is chosen.
struct SelectionGroup
{
    std::uint32_t First = 0;
    std::uint32_t Count = 0;
    SelectionMode Mode = SelectionMode::Best;
    // Another option replaces the current one only when it scores this much more.
    float SwitchMargin = 0.0f;
    float BandWidth = 0.0f;

    [[nodiscard]] bool Contains(std::uint32_t option) const { return option >= First && option - First < Count; }
};

// What a run found of each option it weighed in `group`, a line each: unavailable, its score, or what
// disqualified it and the value that had. `table` is the one the trace was filled from. Nothing for a
// context that did not fit.
[[nodiscard]] std::string DescribeSelectionTrace(const SelectionTrace& trace, const SelectionTable& table,
                                                 const SelectionGroup& group);
[[nodiscard]] std::string DescribeSelectionOption(const SelectionTrace& trace, const SelectionTable& table,
                                                  std::uint32_t option);
// What a qualified option's requirements read, "decision.has_target = 1.000".
[[nodiscard]] std::string DescribeRequirements(const SelectionTrace& trace, const SelectionTable& table,
                                               std::uint32_t option);

// One run of a table: weighs each option the first time something asks about it, and asks
// each question once however many options need it, unless told to ask one again. Owner thread; a pure read of
// the queries it asks. Keeps references to all it is given but the context.
class SelectionRun
{
public:
    SelectionRun(const AuthoredQueryDispatcher* queries, const SelectionTable& table,
                 const SelectionContext& context, SelectionScratch& scratch, SelectionTrace* trace = nullptr);

    // False when the context has too few entities for the table, or a current option it does not have.
    [[nodiscard]] bool Fits() const { return ContextFits; }
    // Whether the option could be chosen. Only while the context fits.
    [[nodiscard]] bool Qualifies(std::uint32_t option) { return Weigh(option).Qualified; }

    // Chooses from `group`. The current option is held only if it is in it.
    [[nodiscard]] SelectionResult Choose(const SelectionGroup& group);
    // Forgets the answers to these of the table's questions, for when what they read has changed since.
    void AskAgain(std::span<const std::uint32_t> questions);

private:
    [[nodiscard]] const SelectionWeight& Weigh(std::uint32_t option);
    [[nodiscard]] SelectionResult Decide(const SelectionGroup& group);
    [[nodiscard]] std::optional<std::uint32_t> Leader(const SelectionGroup& group);
    [[nodiscard]] std::uint32_t PickFromBand(const SelectionGroup& group, std::uint32_t best);
    [[nodiscard]] std::optional<float> Measure(const SelectionConsideration& consideration);
    [[nodiscard]] std::optional<float> Ask(const SelectionQuestion& question);

    const AuthoredQueryDispatcher* Queries;
    const SelectionTable& Table;
    SelectionContext Context;
    SelectionScratch& Scratch;
    SelectionTrace* Trace;
    bool ContextFits;
};
