#include <logic/VerbSequenceRunner.h>

namespace
{
// The producer's ports, then what earlier commands answered.
class SequenceInputs final : public AuthoredInputs
{
public:
    SequenceInputs(const CompiledVerbSequence& sequence, std::span<const AuthoredValue> ports,
                   std::span<const AuthoredValue> results)
        : PortCount(sequence.Ports)
        , Ports(ports)
        , Results(results)
    {
    }

    AuthoredReading Find(std::uint16_t input, AuthoredValue&) const override
    {
        const bool port = input < PortCount;
        const std::span<const AuthoredValue> values = port ? Ports : Results;
        const std::size_t index = port ? input : input - PortCount;
        if (index >= values.size() || (!port && values[index].IsNone()))
            return AuthoredReading::Nothing();
        return { .Value = &values[index] };
    }

private:
    std::uint16_t PortCount;
    std::span<const AuthoredValue> Ports;
    std::span<const AuthoredValue> Results;
};

AuthoredReadContext ContextOf(const SequenceRun& run, const SequenceInputs& inputs)
{
    return { .Entities = run.Entities, .Queries = run.Queries, .Tags = run.Tags, .Inputs = inputs };
}
} // namespace

bool VerbSequenceRunner::Holds(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    const SequenceInputs inputs(sequence, run.Ports, {});
    return !Evaluator.FirstUnmet(sequence.Conditions, sequence.Required, ContextOf(run, inputs));
}

VerbAnswer VerbSequenceRunner::Invoke(const CompiledSequenceCommand& command, const AuthoredReadContext& context,
                                      const SequenceRun& run)
{
    if (!command.Resolved)
        return VerbAdmission::UnresolvedBinding;
    AuthoredValue* answered = command.Result < Results.size() ? &Results[command.Result] : nullptr;
    return Evaluator.Invoke(run.Verbs, command.Binding, command.Inputs, context, run.Source, answered);
}

SequenceOutcome VerbSequenceRunner::Run(const CompiledVerbSequence& sequence, const SequenceRun& run)
{
    SequenceOutcome outcome;
    if (!Holds(sequence, run))
        return outcome;
    outcome.Held = true;
    Results.resize(sequence.Results);
    for (AuthoredValue& result : Results)
        result = AuthoredValue{};
    const SequenceInputs inputs(sequence, run.Ports, Results);
    const AuthoredReadContext context = ContextOf(run, inputs);

    for (std::size_t index = 0; index < sequence.Commands.size(); ++index)
    {
        const CompiledSequenceCommand& command = sequence.Commands[index];
        const VerbAnswer answer = Invoke(command, context, run);
        if (answer.Accepted())
        {
            ++outcome.Invoked;
            continue;
        }
        if (outcome.Failed++ == 0)
        {
            outcome.FirstFailure = answer.Status;
            outcome.FirstFailureDetail = answer.Detail;
            outcome.FirstFailedCommand = static_cast<std::uint32_t>(index);
        }
        if (command.OnFailure == SequenceFailurePolicy::Stop)
        {
            outcome.Stopped = true;
            break;
        }
    }
    return outcome;
}
