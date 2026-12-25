#include <logic/steps/LogicStepRun.h>

#include <core/hash/SplitMix64.h>
#include <logic/steps/LogicStepKind.h>

namespace
{
// The exit after `step`, once whatever failed in it is counted.
std::uint16_t StepAfter(const CompiledLogicStep& step, std::uint16_t index, const LogicStepResult& result,
                        LogicFlowOutcome& outcome)
{
    if (result.What != LogicStepResult::Kind::Failed)
    {
        ++outcome.Done;
        return step.Exits[result.Exit];
    }
    if (outcome.Failed++ == 0)
    {
        outcome.FirstFailure = result.Answer;
        outcome.FirstFailedVerb = result.Verb;
        outcome.FirstFailedStep = index;
    }
    outcome.Stopped = result.Exit == 0 && step.StopsOnFailure;
    return outcome.Stopped ? kNoLogicStep : step.Exits[result.Exit];
}

LogicStepResult RunStep(const CompiledLogicStep& step, LogicStepRun& run)
{
    if (step.Body == nullptr)
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::UnresolvedBinding };
    return step.Kind->Run(step, run);
}
} // namespace

float LogicChoices::Draw()
{
    // Mixed before the draws are counted in, or the next seed would draw the same numbers one draw earlier.
    std::uint64_t seed = Seed;
    std::uint64_t state = SplitMix64(seed) + Drawn++;
    return SplitMix64Unit(state);
}

ConditionAnswer LogicStepRun::Ask(std::span<const std::uint16_t> conditions, std::uint16_t exit)
{
    const ConditionsSettled settled = Evaluator.SettleAll(Table.Conditions, conditions, Read);
    if (settled.By && Settled != nullptr)
        Settled->push_back({ .Step = At, .Exit = exit, .Condition = conditions[*settled.By],
                             .Place = static_cast<std::uint16_t>(*settled.By), .Answer = settled.Answer });
    return settled.Answer;
}

LogicFlowOutcome RunLogicFlow(std::uint16_t first, LogicStepRun& run)
{
    LogicFlowOutcome outcome;
    for (std::uint16_t at = first; at != kNoLogicStep;)
    {
        const CompiledLogicStep& step = run.Table.Steps[at];
        outcome.Step = at;
        run.At = at;
        if (step.Body != nullptr && step.Kind->Run == nullptr)
        {
            outcome.End = LogicFlowEnd::NeedsKeeping;
            return outcome;
        }
        const LogicStepResult result = RunStep(step, run);
        if (run.Ran != nullptr)
            run.Ran->push_back({ .Step = at, .Exit = result.Exit,
                                 .Failed = result.What == LogicStepResult::Kind::Failed, .Answer = result.Answer,
                                 .Verb = result.Verb });
        if (result.What == LogicStepResult::Kind::GoToState || result.What == LogicStepResult::Kind::EndGraph)
        {
            ++outcome.Done;
            outcome.State = result.State;
            outcome.End = result.What == LogicStepResult::Kind::GoToState ? LogicFlowEnd::GoesToState
                                                                         : LogicFlowEnd::EndsGraph;
            return outcome;
        }
        at = StepAfter(step, at, result, outcome);
        if (step.EndsHolds)
        {
            outcome.End = LogicFlowEnd::EndsHolds;
            outcome.Next = at;
            return outcome;
        }
    }
    return outcome;
}
