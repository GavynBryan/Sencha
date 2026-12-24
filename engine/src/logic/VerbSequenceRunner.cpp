#include <logic/VerbSequenceRunner.h>

namespace
{
// The producer's ports, then its slots, then what earlier commands answered.
class SequenceMemory final : public LogicStepMemory
{
public:
    SequenceMemory(const CompiledVerbSequence& sequence, const SequenceRun& run, std::span<AuthoredValue> results)
        : Sequence(sequence)
        , Run(run)
        , FirstResult(sequence.Ports + sequence.Slots.size())
        , Results(results)
    {
    }

    AuthoredReading Find(std::uint16_t input, AuthoredValue& scratch) const override
    {
        if (input < Sequence.Ports)
            return input < Run.Ports.size() ? AuthoredReading{ .Value = &Run.Ports[input] } : AuthoredReading::Nothing();
        if (input < FirstResult)
            return ReadSlotEntity(Run.Entities, Run.Slots, Sequence.Slots[input - Sequence.Ports], scratch);
        const std::size_t result = input - FirstResult;
        if (result >= Results.size() || Results[result].IsNone())
            return AuthoredReading::Nothing();
        return { .Value = &Results[result] };
    }

    AuthoredValue* Writable(std::uint16_t input) override
    {
        const bool result = input >= FirstResult && input - FirstResult < Results.size();
        return result ? &Results[input - FirstResult] : nullptr;
    }

private:
    const CompiledVerbSequence& Sequence;
    const SequenceRun& Run;
    std::size_t FirstResult;
    std::span<AuthoredValue> Results;
};

AuthoredReadContext ContextOf(const SequenceRun& run, const SequenceMemory& memory)
{
    return { .Entities = run.Entities, .Queries = run.Queries, .Tags = run.Tags, .Inputs = memory };
}
} // namespace

bool VerbSequenceRunner::Holds(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    const SequenceMemory memory(sequence, run, {});
    return !Evaluator.FirstUnmet(sequence.Table.Conditions, sequence.Required, ContextOf(run, memory));
}

SequenceOutcome VerbSequenceRunner::Run(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    SequenceOutcome outcome{ .Held = Holds(sequence, run), .Commands = {} };
    if (!outcome.Held || sequence.Table.Steps.empty())
        return outcome;
    Results.assign(sequence.Table.Values - sequence.Ports - sequence.Slots.size(), AuthoredValue{});
    SequenceMemory memory(sequence, run, Results);
    LogicStepRun steps{ .Table = sequence.Table,
                        .Evaluator = Evaluator,
                        .Read = ContextOf(run, memory),
                        .Memory = memory,
                        .Verbs = run.Verbs,
                        .Events = run.Events,
                        .Source = run.Source };
    outcome.Commands = RunLogicFlow(0, steps);
    return outcome;
}
