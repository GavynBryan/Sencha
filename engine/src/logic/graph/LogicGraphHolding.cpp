#include "LogicGraphHolding.h"

#include <authored/VerbDispatcher.h>
#include <ecs/World.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

namespace
{
const CompiledLogicHold& HoldBody(const LogicGraphRun& run, std::uint16_t step)
{
    return LogicBodyOf<CompiledLogicHold>(run.StepOf(step));
}

// What one argument of a call is, once its inputs are `given`.
const AuthoredValue& ArgumentOf(const CompiledVerbBinding& binding, const std::vector<CompiledAuthoredValue>& given,
                                std::size_t slot)
{
    for (std::size_t input = 0; input < binding.Inputs.size(); ++input)
        for (const VerbInputDestination& filled : binding.Inputs[input].Destinations)
            if (filled.ArgumentSlot == slot)
                return given[input].Constant;
    return binding.Constants.At(slot);
}

// Inputs are the same when they go by the same key. One without a key is read anew instead.
bool IsSameInput(std::uint16_t left, const CompiledLogicSteps& leftIn, std::uint16_t right,
                 const CompiledLogicSteps& rightIn)
{
    if (left == kNoAuthoredInput || right == kNoAuthoredInput)
        return left == right;
    const std::string& key = leftIn.InputNames[left].Key;
    return !key.empty() && key == rightIn.InputNames[right].Key;
}

bool ReadsTheSame(const CompiledAuthoredValue& left, const CompiledLogicSteps& leftIn,
                  const CompiledAuthoredValue& right, const CompiledLogicSteps& rightIn)
{
    return left.Source == right.Source && left.Constant == right.Constant && left.Query == right.Query
        && left.Member == right.Member && left.Scale == right.Scale
        && IsSameInput(left.Input, leftIn, right.Input, rightIn) && IsSameInput(left.Frame, leftIn, right.Frame, rightIn)
        && std::ranges::equal(left.Arguments, right.Arguments, [&](const auto& mine, const auto& other) {
               return ReadsTheSame(mine, leftIn, other, rightIn);
           });
}

bool CameFromTheSame(const LogicHoldBefore& before, std::string_view argument, const CompiledAuthoredValue& now,
                     const CompiledLogicSteps& steps)
{
    if (before.Call == nullptr)
        return true;
    const auto input = std::ranges::find(before.Call->Binding.Inputs, argument, &VerbCompiledInput::Name);
    return input != before.Call->Binding.Inputs.end()
        && ReadsTheSame(before.Call->Inputs[static_cast<std::size_t>(input - before.Call->Binding.Inputs.begin())],
                        *before.Steps, now, steps);
}

bool FitsInput(const VerbCompiledInput& input, const AuthoredValue& value, const World& world)
{
    return std::ranges::all_of(input.Destinations, [&](const VerbInputDestination& filled) {
        return AuthoredValueSatisfiesField(WithEntitiesHere(value, world), filled.Expected);
    });
}

bool MayComeBack(AuthoredAbsence absence)
{
    return absence == AuthoredAbsence::NotKnown || absence == AuthoredAbsence::Away;
}

LeaseKeys KeysOf(const LogicGraphRun& run)
{
    return LeaseKeys(run.Self, "logic graph", 0);
}

LogicGraphDid DidOf(LogicHold::Status status)
{
    switch (status)
    {
    case LogicHold::Status::Waiting: return LogicGraphDid::HoldWaits;
    case LogicHold::Status::Held: return LogicGraphDid::HoldTaken;
    case LogicHold::Status::Completed: return LogicGraphDid::HoldCompleted;
    case LogicHold::Status::Failed: return LogicGraphDid::HoldFailed;
    case LogicHold::Status::Free: break;
    }
    return LogicGraphDid::HoldReleased;
}

LogicHold::Status StatusOf(LeaseStanding standing)
{
    switch (standing)
    {
    case LeaseStanding::Held: return LogicHold::Status::Held;
    case LeaseStanding::Completed: return LogicHold::Status::Completed;
    case LeaseStanding::Failed: break;
    }
    return LogicHold::Status::Failed;
}
} // namespace

LogicHold::Status HoldStatusNow(const LogicGraphRun& run, const LogicHold& hold, const World& world,
                                VerbDispatcher& verbs)
{
    if (hold.Is != LogicHold::Status::Held)
        return hold.Is;
    const LeaseOwner owner = KeysOf(run).Owner(hold.Number);
    const VerbId verb = HoldBody(run, hold.Step).Call.Binding.Verb;
    return verbs.HasLostTarget(world, verb, owner) ? hold.Is : StatusOf(verbs.StandingOf(world, verb, owner));
}

bool AsksForTheSameLease(const LogicLeaseAsked& left, const LogicLeaseAsked& right)
{
    if (left.Binding.Verb != right.Binding.Verb || left.Given.size() != left.Binding.Inputs.size()
        || right.Given.size() != right.Binding.Inputs.size()
        || left.Binding.Constants.Size() != right.Binding.Constants.Size())
        return false;
    for (std::size_t slot = 0; slot < left.Binding.Constants.Size(); ++slot)
        if (!(ArgumentOf(left.Binding, left.Given, slot) == ArgumentOf(right.Binding, right.Given, slot)))
            return false;
    return true;
}

LogicGraphHolding::LogicGraphHolding(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
    : Run(run)
    , Host(host)
    , Scratch(scratch)
    , Keys(KeysOf(run))
{
}

VerbInvocationSource LogicGraphHolding::SourceFor(const PersistableRef& instigator) const
{
    return { .Producer = Run.Self, .Instigator = ResolvePersistableRef(Host.Entities, instigator), .Tick = Host.Tick, .RelayToPeers = true };
}

LogicHold& LogicGraphHolding::HoldAt(std::uint16_t step, std::uint16_t instance)
{
    return Run.Holds[HoldBody(Run, step).First + instance];
}

const LogicHold& LogicGraphHolding::HoldOf(std::uint16_t step, LogicPlace place) const
{
    const std::uint16_t instance = Run.Graph->Table.InstanceOf(Run.StepOf(step).Frame, place.Frame, place.Instance);
    return Run.Holds[HoldBody(Run, step).First + instance];
}

std::optional<AuthoredAbsence> LogicGraphHolding::ReadInput(const CompiledAuthoredValue& input, LogicPlace place,
                                                            AuthoredValue& out)
{
    const LogicGraphMemory memory(Run, Host.Entities, place);
    const AuthoredReading read = Scratch.Evaluator.ReadToKeep(input, LogicReadContext(Host, memory), out);
    if (read.Value == nullptr)
        return read.Absence;
    NameEntitiesByIdentity(Host.Entities, out);
    return std::nullopt;
}

std::optional<AuthoredAbsence> LogicGraphHolding::ReadGiven(std::uint16_t step, LogicPlace place,
                                                            std::vector<CompiledAuthoredValue>& out)
{
    const std::vector<CompiledAuthoredValue>& inputs = HoldBody(Run, step).Call.Inputs;
    out.resize(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i)
        if (const std::optional<AuthoredAbsence> missing = ReadInput(inputs[i], place, out[i].Constant))
        {
            out.clear();
            return missing;
        }
    return std::nullopt;
}

bool LogicGraphHolding::GiveAsBefore(LogicHold& hold, const LogicHoldBefore& before)
{
    const CompiledVerbCall& call = HoldBody(Run, hold.Step).Call;
    const LogicPlace place{ Run.StepOf(hold.Step).Frame, hold.Instance };
    hold.Given.assign(call.Inputs.size(), {});
    for (std::size_t i = 0; i < call.Inputs.size(); ++i)
    {
        const VerbCompiledInput& input = call.Binding.Inputs[i];
        const auto given = std::ranges::find(before.Given, input.Name, &LogicGraphSnapshot::Given::Argument);
        AuthoredValue& value = hold.Given[i].Constant;
        if (given != before.Given.end() && FitsInput(input, given->Is, Host.Entities)
            && CameFromTheSame(before, input.Name, call.Inputs[i], Run.Graph->Table))
            value = given->Is;
        else if (ReadInput(call.Inputs[i], place, value))
        {
            hold.Given.clear();
            return false;
        }
    }
    if (before.Call == nullptr)
        return true;
    std::vector<CompiledAuthoredValue> then(before.Given.size());
    for (std::size_t i = 0; i < then.size(); ++i)
        then[i].Constant = before.Given[i].Is;
    return AsksForTheSameLease({ .Binding = before.Call->Binding, .Given = then },
                               { .Binding = call.Binding, .Given = hold.Given });
}

void LogicGraphHolding::Record(const LogicHold& hold, LogicGraphRecord record)
{
    record.Part = Run.Parts[hold.Part].Part;
    record.Instance = hold.Instance;
    record.Step = hold.Step;
    record.Verb = HoldBody(Run, hold.Step).Call.Binding.Verb;
    KeepLogicGraphRecord(Run, Host, std::move(record), Scratch.Records);
}

void LogicGraphHolding::RecordStanding(std::uint16_t part)
{
    for (const LogicHold& hold : Run.Holds)
        if (hold.Is != LogicHold::Status::Free && hold.Part == part)
            Record(hold, { .Did = DidOf(hold.Is), .Already = true, .Failed = hold.Is == LogicHold::Status::Failed });
}

void LogicGraphHolding::Settle(LogicHold& hold, LogicHold::Status status, const VerbAnswer& answer)
{
    if (hold.Is == status)
        return;
    Record(hold, { .Did = DidOf(status), .Failed = status == LogicHold::Status::Failed, .Answer = answer });
    ++Run.Changes;
    hold.Is = status;
}

bool LogicGraphHolding::NamesAnEnded(const LogicHold& hold) const
{
    const CompiledVerbBinding& binding = HoldBody(Run, hold.Step).Call.Binding;
    for (std::size_t slot = 0; slot < binding.Constants.Size(); ++slot)
    {
        PersistentEntityId identity;
        if (ArgumentOf(binding, hold.Given, slot).TryGetPersistentEntity(identity)
            && FindEntity(Host.Entities, identity).Presence == EntityPresence::Ended)
            return true;
    }
    return false;
}

void LogicGraphHolding::Acquire(LogicHold& hold)
{
    const CompiledVerbBinding& binding = HoldBody(Run, hold.Step).Call.Binding;
    const LogicGraphMemory memory(Run, Host.Entities, {});
    const VerbAnswer answer =
        Scratch.Evaluator.AcquireLease(Host.Verbs, binding, hold.Given, LogicReadContext(Host, memory),
                                       Keys.Owner(hold.Number), SourceFor(hold.Instigator));
    if (answer.Accepted())
        Settle(hold, LogicHold::Status::Held);
    else if (answer.Status == VerbAdmission::UnresolvedReference && !NamesAnEnded(hold))
        Settle(hold, LogicHold::Status::Waiting);
    else
        Settle(hold, LogicHold::Status::Failed, answer);
}

void LogicGraphHolding::AcquireUnless(LogicHold& hold, std::optional<AuthoredAbsence> missing)
{
    if (!missing)
        Acquire(hold);
    else if (MayComeBack(*missing))
        Settle(hold, LogicHold::Status::Waiting);
    else
        Settle(hold, LogicHold::Status::Failed,
               *missing == AuthoredAbsence::Gone ? VerbAdmission::UnresolvedReference
                                                     : VerbAdmission::InvalidArguments);
}

LogicHold::Status LogicGraphHolding::TakeForFlow(std::uint16_t step, std::uint16_t flow)
{
    const LogicFlow& holder = Run.Flows[flow];
    LogicHold& hold = HoldAt(step, holder.Instance);
    hold.Going = hold.Is != LogicHold::Status::Free;
    LetGo();
    hold.Step = step;
    hold.Instance = holder.Instance;
    hold.Part = holder.Part;
    hold.Flow = flow;
    hold.Instigator = holder.Instigator;
    AcquireUnless(hold, ReadGiven(step, { Run.StepOf(step).Frame, holder.Instance }, hold.Given));
    return hold.Is;
}

void LogicGraphHolding::ReadWanted(std::uint16_t part, const CompiledLogicState& state)
{
    const std::size_t count = state.EndStep - state.FirstHold;
    if (Scratch.Wanted.size() < count)
        Scratch.Wanted.resize(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::uint16_t step = static_cast<std::uint16_t>(state.FirstHold + i);
        LogicGraphScratch::WantedHold& wanted = Scratch.Wanted[i];
        wanted.Missing = ReadGiven(step, { Run.StepOf(step).Frame, Run.Parts[part].Instance }, wanted.Given);
    }
}

LogicHold* LogicGraphHolding::AlreadyHeld(std::uint16_t part, std::uint16_t step,
                                          const LogicGraphScratch::WantedHold& wanted)
{
    if (wanted.Missing)
        return nullptr;
    const LogicLeaseAsked asked{ .Binding = HoldBody(Run, step).Call.Binding, .Given = wanted.Given };
    const auto held = std::ranges::find_if(Run.Holds, [&](const LogicHold& hold) {
        return hold.Is != LogicHold::Status::Free && hold.Is != LogicHold::Status::Failed && hold.Part == part
            && hold.Flow == kNoLogicFlow && !hold.Kept
            && AsksForTheSameLease({ .Binding = HoldBody(Run, hold.Step).Call.Binding, .Given = hold.Given }, asked);
    });
    return held != Run.Holds.end() ? &*held : nullptr;
}

void LogicGraphHolding::HoldForState(std::uint16_t part, const CompiledLogicState& state)
{
    ReadWanted(part, state);
    const std::uint16_t instance = Run.Parts[part].Instance;
    for (std::uint16_t step = state.FirstHold; step < state.EndStep; ++step)
    {
        LogicGraphScratch::WantedHold& wanted = Scratch.Wanted[step - state.FirstHold];
        if (LogicHold* held = AlreadyHeld(part, step, wanted))
        {
            Record(*held, { .Did = LogicGraphDid::HoldPassedOn });
            LogicHold& hold = HoldAt(step, instance);
            std::swap(hold, *held);
            // The same values, in the order this step is given them.
            std::swap(hold.Given, wanted.Given);
            hold.Step = step;
            hold.Kept = true;
            Record(hold, { .Did = DidOf(hold.Is), .Already = true });
        }
    }
    for (LogicHold& hold : Run.Holds)
    {
        hold.Going = hold.Is != LogicHold::Status::Free && hold.Part == part && !hold.Kept;
        hold.Kept = false;
    }
    LetGo();
    for (std::uint16_t step = state.FirstHold; step < state.EndStep; ++step)
    {
        LogicHold* hold = ClaimForState(part, step);
        if (hold == nullptr)
            continue;
        LogicGraphScratch::WantedHold& wanted = Scratch.Wanted[step - state.FirstHold];
        std::swap(hold->Given, wanted.Given);
        AcquireUnless(*hold, wanted.Missing);
    }
}

LogicHold* LogicGraphHolding::ClaimForState(std::uint16_t part, std::uint16_t step)
{
    const LogicPartRun& run = Run.Parts[part];
    LogicHold& hold = HoldAt(step, run.Instance);
    if (hold.Is != LogicHold::Status::Free)
        return nullptr;
    hold.Step = step;
    hold.Instance = run.Instance;
    hold.Part = part;
    hold.Flow = kNoLogicFlow;
    hold.Instigator = run.Instigator;
    return &hold;
}

// What it is given stays as it was when it was first read.
void LogicGraphHolding::TryAgain(LogicHold& hold)
{
    const bool read = hold.Given.size() == HoldBody(Run, hold.Step).Call.Inputs.size();
    AcquireUnless(hold, read ? std::nullopt
                             : ReadGiven(hold.Step, { Run.StepOf(hold.Step).Frame, hold.Instance }, hold.Given));
}

void LogicGraphHolding::Look()
{
    for (LogicHold& hold : Run.Holds)
    {
        if (hold.Is == LogicHold::Status::Waiting)
            TryAgain(hold);
        if (hold.Is != LogicHold::Status::Held)
            continue;
        const LeaseOwner owner = Keys.Owner(hold.Number);
        const VerbId verb = HoldBody(Run, hold.Step).Call.Binding.Verb;
        if (Host.Verbs.HasLostTarget(Host.Entities, verb, owner))
        {
            (void)Host.Verbs.ReleaseLease(verb, owner, SourceFor(hold.Instigator));
            Acquire(hold);
            continue;
        }
        Settle(hold, StatusOf(Host.Verbs.StandingOf(Host.Entities, verb, owner)));
    }
}

void LogicGraphHolding::MarkFlow(std::uint16_t flow)
{
    for (LogicHold& hold : Run.Holds)
        hold.Going |= hold.Is != LogicHold::Status::Free && hold.Flow == flow;
}

void LogicGraphHolding::MarkPart(std::uint16_t part)
{
    for (LogicHold& hold : Run.Holds)
        hold.Going |= hold.Is != LogicHold::Status::Free && hold.Part == part;
}

void LogicGraphHolding::MarkUntil(std::uint16_t step, LogicPlace place)
{
    for (LogicHold& hold : Run.Holds)
        hold.Going |= hold.Is != LogicHold::Status::Free && HoldBody(Run, hold.Step).Until == step
            && Run.Graph->Table.OnOneLine(Run.StepOf(hold.Step).Frame, hold.Instance, place.Frame, place.Instance);
}

void LogicGraphHolding::LetGo()
{
    if (std::ranges::none_of(Run.Holds, &LogicHold::Going))
        return;
    Host.Verbs.ReleaseLeases(Keys, SourceFor({}), [&](const HeldLease& lease) {
        const auto hold = std::ranges::find(Run.Holds, Keys.NumberOf(lease.Owner), &LogicHold::Number);
        return hold != Run.Holds.end() && hold->Going;
    });
    for (LogicHold& hold : Run.Holds)
        if (std::exchange(hold.Going, false))
        {
            Record(hold, { .Did = LogicGraphDid::HoldReleased });
            hold.Is = LogicHold::Status::Free;
        }
}

void LogicGraphHolding::LetGoOfOthers(std::span<const std::uint16_t> kept)
{
    Host.Verbs.ReleaseLeases(Keys, SourceFor({}), [&](const HeldLease& lease) {
        return std::ranges::find(kept, Keys.NumberOf(lease.Owner)) == kept.end();
    });
}

void LogicGraphHolding::PassOn(std::uint16_t flow, std::uint16_t to)
{
    for (LogicHold& hold : Run.Holds)
        if (hold.Is != LogicHold::Status::Free && hold.Flow == flow)
            hold.Flow = to;
}
