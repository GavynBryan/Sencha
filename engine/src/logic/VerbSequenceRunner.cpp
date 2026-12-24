#include <logic/VerbSequenceRunner.h>

namespace
{
// The producer's ports, then what earlier commands answered.
class SequenceMemory final : public LogicStepMemory
{
public:
    SequenceMemory(std::span<const AuthoredValue> ports, std::uint16_t portCount, std::span<AuthoredValue> results)
        : Ports(ports)
        , PortCount(portCount)
        , Results(results)
    {
    }

    AuthoredReading Find(std::uint16_t input, AuthoredValue&) const override
    {
        if (input < PortCount)
            return input < Ports.size() ? AuthoredReading{ .Value = &Ports[input] } : AuthoredReading::Nothing();
        const std::size_t result = input - PortCount;
        if (result >= Results.size() || Results[result].IsNone())
            return AuthoredReading::Nothing();
        return { .Value = &Results[result] };
    }

    AuthoredValue* Writable(std::uint16_t input) override
    {
        const bool result = input >= PortCount && static_cast<std::size_t>(input - PortCount) < Results.size();
        return result ? &Results[input - PortCount] : nullptr;
    }

private:
    std::span<const AuthoredValue> Ports;
    std::uint16_t PortCount;
    std::span<AuthoredValue> Results;
};

AuthoredReadContext ContextOf(const SequenceRun& run, const SequenceMemory& memory)
{
    return { .Entities = run.Entities, .Queries = run.Queries, .Tags = run.Tags, .Inputs = memory };
}
} // namespace

bool VerbSequenceRunner::Holds(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    const SequenceMemory memory(run.Ports, sequence.Ports, {});
    return !Evaluator.FirstUnmet(sequence.Table.Conditions, sequence.Required, ContextOf(run, memory));
}

SequenceOutcome VerbSequenceRunner::Run(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    SequenceOutcome outcome{ .Held = Holds(sequence, run), .Commands = {} };
    if (!outcome.Held || sequence.Table.Steps.empty())
        return outcome;
    Results.assign(sequence.Table.Values - sequence.Ports, AuthoredValue{});
    SequenceMemory memory(run.Ports, sequence.Ports, Results);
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
