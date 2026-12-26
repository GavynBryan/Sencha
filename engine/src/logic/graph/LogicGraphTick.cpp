#include "LogicGraphTick.h"

#include "GraphStep.h"

#include <ecs/World.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>
#include <time/SimClock.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace
{
using FlowStatus = LogicFlow::Status;
using PartStatus = LogicPartRun::Status;

// The first of `flows` in the order they began that `picks` picks, begun after `after`.
template<typename Picks>
std::uint16_t EarliestFlow(const std::vector<LogicFlow>& flows, Picks&& picks,
                           std::uint64_t after = 0)
{
    std::uint16_t earliest = kNoLogicFlow;
    for (std::size_t i = 0; i < flows.size(); ++i)
        if (flows[i].Is != FlowStatus::Free && flows[i].Order > after && picks(flows[i])
            && (earliest == kNoLogicFlow || flows[i].Order < flows[earliest].Order))
            earliest = static_cast<std::uint16_t>(i);
    return earliest;
}
} // namespace

LogicGraphTick::LogicGraphTick(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
    : Run(run)
    , Host(host)
    , Scratch(scratch)
    , Holding(run, host, scratch)
    , Hearing(run, host, scratch)
{
}

LogicPlace LogicGraphTick::PlaceOf(const LogicFlow& flow) const
{
    return { .Frame = Run.StepOf(flow.At).Frame, .Instance = flow.Instance };
}

LogicPlace LogicGraphTick::PlaceOf(const LogicPartRun& part) const
{
    return { .Frame = Run.PartOf(part).Frame, .Instance = part.Instance };
}

LogicGraphRecord LogicGraphTick::DoneBy(const LogicPartRun& part, LogicGraphDid did)
{
    return { .Did = did, .Part = part.Part, .Instance = part.Instance, .State = part.State };
}

LogicGraphRecord LogicGraphTick::DoneBy(const LogicFlow& flow, LogicGraphDid did) const
{
    return { .Did = did, .Part = Run.Parts[flow.Part].Part, .Instance = flow.Instance, .Step = flow.At };
}

void LogicGraphTick::RecordStanding(std::uint16_t part)
{
    const auto stands = [&](LogicGraphRecord record) {
        record.Already = true;
        KeepLogicGraphRecord(Run, Host, std::move(record), Scratch.Records);
    };
    stands(DoneBy(Run.Parts[part], LogicGraphDid::EnteredState));
    for (const LogicFlow& flow : Run.Flows)
        if (flow.Part == part && (flow.Is == FlowStatus::Waiting || flow.Is == FlowStatus::Joining))
            stands(DoneBy(flow, LogicGraphDid::BeganToWait));
    Holding.RecordStanding(part);
}

void LogicGraphTick::Record(LogicGraphRecord record)
{
    KeepLogicGraphRecord(Run, Host, std::move(record), Scratch.Records);
    ++Run.Changes;
}

bool LogicGraphTick::IsOver() const
{
    return Run.HasEnded() || !Host.Entities.IsAlive(Run.Self);
}

std::size_t LogicGraphTick::Do()
{
    ++Run.Now;
    if (!IsOver())
    {
        FillLogicGraphSlots(Run, Host, Scratch.Records);
        if (Run.Parts.front().Is == PartStatus::Idle)
        {
            Record({ .Did = LogicGraphDid::Started });
            StartPart(0, kNoLogicFlow, {});
        }
        else
        {
            LeaveStates();
        }
        Holding.Look();
        RunReady();
        HearEvents();
        GoOnFromWaits();
    }
    // What came while it ran is for the next tick, whenever it says it happened.
    const auto arrived = Run.Inbox.begin() + static_cast<std::ptrdiff_t>(Run.Arrived);
    Run.Inbox.erase(std::remove_if(Run.Inbox.begin(), arrived,
                                   [&](const LogicHeardEvent& heard) { return heard.Tick < Host.Now(); }),
                    arrived);
    Run.Arrived = 0;
    return Steps;
}

void LogicGraphTick::Stop()
{
    if (!Run.IsStarted() || Run.Parts.front().Is != PartStatus::Running)
        return;
    CancelFlowsOf(0, LogicFlowStopped::GraphStopped);
    Holding.MarkPart(0);
    Holding.LetGo();
    StopPart(0, LogicFlowStopped::GraphStopped);
}

void LogicGraphTick::StopPart(std::uint16_t part, LogicFlowStopped why)
{
    LogicGraphRecord stopped = DoneBy(Run.Parts[part], LogicGraphDid::Stopped);
    stopped.Stopped = why;
    Record(std::move(stopped));
    Run.Parts[part].Is = PartStatus::Idle;
}

void LogicGraphTick::StartPart(std::uint16_t part, std::uint16_t runBy, PersistableRef instigator)
{
    LogicPartRun& run = Run.Parts[part];
    run.Is = PartStatus::Running;
    run.RunBy = runBy;
    for (const CompiledLogicVariable& variable : Run.PartOf(run).Variables)
        SetVariable(part, variable);
    EnterState(part, Run.PartOf(run).Start, instigator);
}

void LogicGraphTick::SetVariable(std::uint16_t part, const CompiledLogicVariable& variable)
{
    const LogicPlace place = PlaceOf(Run.Parts[part]);
    const LogicGraphMemory memory(Run, Host.Entities, place);
    const std::uint32_t at = Run.Graph->Table.PlaceOf(variable.Input, place.Frame, place.Instance);
    AuthoredValue starts;
    const bool given =
        Scratch.Evaluator.ReadToKeep(variable.Starts, LogicReadContext(Host, memory), starts).Value != nullptr
        && !starts.IsNone();
    ForgetLogicValue(Run, variable.Field, at);
    if (!given)
        return;
    NameEntitiesByIdentity(Host.Entities, starts);
    Run.Values[at] = std::move(starts);
}

void LogicGraphTick::ForgetAnswers(const LogicPartRun& part, const CompiledLogicState& state)
{
    const CompiledLogicSteps& table = Run.Graph->Table;
    const LogicPlace within = PlaceOf(part);
    for (std::uint16_t step = state.FirstStep; step < state.FirstHold; ++step)
    {
        if (table.Steps[step].Result == kNoAuthoredInput)
            continue;
        const LogicInputPlace& place = table.Inputs[table.Steps[step].Result];
        for (std::uint16_t i = 0; i < table.Frames[place.Frame].Instances; ++i)
            if (table.Contains(within.Frame, within.Instance, place.Frame, i))
                Run.Values[place.First + i] = AuthoredValue{};
    }
}

void LogicGraphTick::EnterState(std::uint16_t part, std::uint16_t state, PersistableRef instigator)
{
    LogicPartRun& run = Run.Parts[part];
    run.State = state;
    run.Entered = Host.Now();
    run.Instigator = instigator;
    Record(DoneBy(run, LogicGraphDid::EnteredState));
    const CompiledLogicState& entered = Run.StateOf(run);
    ForgetAnswers(run, entered);
    Holding.HoldForState(part, entered);
    for (std::uint16_t step = entered.FirstStep; step < entered.FirstHold; ++step)
        if (Run.StepOf(step).Kind->Part == LogicStepPart::Start
            && LogicBodyOf<CompiledLogicStart>(Run.StepOf(step)).OnEntering)
            BeginAt(step, part, instigator);
}

void LogicGraphTick::ChangeState(std::uint16_t part, std::uint16_t state, PersistableRef instigator)
{
    CancelFlowsOf(part, LogicFlowStopped::StateLeft);
    Holding.LetGo();
    Run.Parts[part].Changed = Host.Now();
    EnterState(part, state, instigator);
}

void LogicGraphTick::EndPart(std::uint16_t part)
{
    CancelFlowsOf(part, LogicFlowStopped::GraphEnded);
    Holding.MarkPart(part);
    Holding.LetGo();
    LogicPartRun& run = Run.Parts[part];
    Record(DoneBy(run, LogicGraphDid::Ended));
    run.Is = run.RunBy == kNoLogicFlow ? PartStatus::Ended : PartStatus::Idle;
    if (run.RunBy != kNoLogicFlow)
        LeaveStep(run.RunBy, 0);
}

// Each part after the one it is within, so a state that is left takes the graphs in it along.
void LogicGraphTick::LeaveStates()
{
    for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
        if (Run.Parts[part].Is == PartStatus::Running && !TakeExit(part))
            TakePutOffChange(part);
}

bool LogicGraphTick::LetsOut(std::uint16_t part, std::uint16_t index, PersistableRef& instigator)
{
    const LogicPartRun& run = Run.Parts[part];
    const CompiledLogicExit& exit = Run.StateOf(run).Exits[index];
    const LogicPlace place = PlaceOf(run);
    if (!exit.Heard.Event.IsValid())
    {
        const LogicGraphMemory memory(Run, Host.Entities, place);
        return Scratch.Evaluator.AnswerAll(Run.Graph->Table.Conditions, exit.Heard.When, LogicReadContext(Host, memory))
            == ConditionAnswer::Yes;
    }
    for (std::size_t i = 0; i < Run.Arrived; ++i)
    {
        const LogicHeardEvent& heard = Run.Inbox[i];
        LogicGraphRecord turned = DoneBy(run, LogicGraphDid::TurnedEventAway);
        turned.Exit = index;
        if (heard.Tick >= Host.Now() || heard.Tick < run.Entered
            || !Takes(exit.Heard, heard, place, std::move(turned)))
            continue;
        instigator = Hearing.InstigatorOf(exit.Heard, heard);
        return true;
    }
    return false;
}

bool LogicGraphTick::TakeExit(std::uint16_t part)
{
    const LogicPartRun& run = Run.Parts[part];
    const std::vector<CompiledLogicExit>& exits = Run.StateOf(run).Exits;
    for (std::uint16_t i = 0; i < exits.size(); ++i)
    {
        PersistableRef instigator = run.Instigator;
        if (!LetsOut(part, i, instigator))
            continue;
        LogicGraphRecord left = DoneBy(run, LogicGraphDid::LeftState);
        left.Exit = i;
        Record(std::move(left));
        if (exits[i].To == kNoLogicState)
            EndPart(part);
        else
            ChangeState(part, exits[i].To, instigator);
        return true;
    }
    return false;
}

void LogicGraphTick::TakePutOffChange(std::uint16_t part)
{
    const std::uint16_t leaving = EarliestFlow(
        Run.Flows, [&](const LogicFlow& flow) { return flow.Is == FlowStatus::Leaving && flow.Part == part; });
    if (leaving != kNoLogicFlow)
        ChangeState(part, Run.Flows[leaving].GoesTo, Run.Flows[leaving].Instigator);
}

void LogicGraphTick::Begin(const LogicFlow& flow)
{
    const auto free = std::ranges::find(Run.Flows, FlowStatus::Free, &LogicFlow::Is);
    assert(free != Run.Flows.end() && "a graph is measured to have room for every flow it can start");
    if (free == Run.Flows.end())
        return;
    *free = flow;
    free->Is = FlowStatus::Ready;
    free->Order = ++Run.NextOrder;
}

void LogicGraphTick::BeginAt(std::uint16_t start, std::uint16_t part, PersistableRef instigator)
{
    LogicFlow flow{ .At = start, .Began = start, .Part = part, .Instance = Run.Parts[part].Instance,
                    .Instigator = instigator };
    Record(DoneBy(flow, LogicGraphDid::BeganFlow));
    flow.At = Run.StepOf(start).Exits.front();
    Begin(flow);
}

void LogicGraphTick::RunReady()
{
    while (!IsOver())
    {
        const std::uint16_t ready =
            EarliestFlow(Run.Flows, [](const LogicFlow& flow) { return flow.Is == FlowStatus::Ready; });
        if (ready == kNoLogicFlow)
            return;
        Advance(ready);
    }
}

void LogicGraphTick::KeepWritten()
{
    for (const std::uint32_t place : Scratch.Written)
        NameEntitiesByIdentity(Host.Entities, Run.Values[place]);
}

void LogicGraphTick::RecordRan(std::uint16_t flow)
{
    const LogicGraphRecord by = DoneBy(Run.Flows[flow], LogicGraphDid::RanStep);
    // No step runs twice before a wait, and both lists are in the order they ran.
    auto settled = Scratch.Settled.cbegin();
    for (const LogicStepRan& ran : Scratch.Ran)
    {
        for (; settled != Scratch.Settled.cend() && settled->Step == ran.Step; ++settled)
            Record({ .Did = LogicGraphDid::ConditionSettled, .Part = by.Part, .Instance = by.Instance,
                     .Step = settled->Step, .Exit = settled->Exit, .Condition = settled->Condition,
                     .Said = settled->Answer });
        Record({ .Did = LogicGraphDid::RanStep, .Part = by.Part, .Instance = by.Instance, .Step = ran.Step,
                 .Exit = ran.Exit, .Failed = ran.Failed, .Answer = ran.Answer, .Verb = ran.Verb });
    }
    Steps += Scratch.Ran.size();
}

LogicFlowOutcome LogicGraphTick::RunSteps(std::uint16_t flow)
{
    const LogicFlow& at = Run.Flows[flow];
    Scratch.Written.clear();
    Scratch.Ran.clear();
    Scratch.Settled.clear();
    LogicGraphMemory memory(Run, Host.Entities, PlaceOf(at), &Scratch.Written);
    LogicStepRun steps{
        .Table = Run.Graph->Table,
        .Evaluator = Scratch.Evaluator,
        .Read = LogicReadContext(Host, memory),
        .Memory = memory,
        .Verbs = Host.Verbs,
        .Events = &Host.Events,
        .Source = { .Producer = Run.Self,
                    .Instigator = ResolvePersistableRef(Host.Entities, at.Instigator),
                    .Tick = Host.Tick,
                    .RelayToPeers = true },
        .Choices = &Run.Choices,
        .Ran = &Scratch.Ran,
        .Settled = &Scratch.Settled,
    };
    const LogicFlowOutcome outcome = RunLogicFlow(at.At, steps);
    KeepWritten();
    RecordRan(flow);
    return outcome;
}

void LogicGraphTick::Advance(std::uint16_t flow)
{
    if (Run.Flows[flow].At == kNoLogicStep)
        return EndFlow(flow);
    const LogicFlowOutcome outcome = RunSteps(flow);
    if (IsOver())
        return;
    switch (outcome.End)
    {
    case LogicFlowEnd::Finished: return EndFlow(flow);
    case LogicFlowEnd::EndsHolds: return GoOn(flow, outcome.Step, outcome.Next);
    case LogicFlowEnd::GoesToState: return GoTo(flow, outcome.State);
    case LogicFlowEnd::EndsGraph:
        Run.Flows[flow].Is = FlowStatus::Leaving;
        return EndPart(Run.Flows[flow].Part);
    case LogicFlowEnd::NeedsKeeping: return Keep(flow, outcome.Step);
    }
}

void LogicGraphTick::GoOn(std::uint16_t flow, std::uint16_t step, std::uint16_t next)
{
    LogicFlow& at = Run.Flows[flow];
    if (Run.StepOf(step).EndsHolds)
    {
        Holding.MarkUntil(step, { .Frame = Run.StepOf(step).Frame, .Instance = at.Instance });
        Holding.LetGo();
    }
    at.At = next;
    at.Is = FlowStatus::Ready;
}

void LogicGraphTick::LeaveStep(std::uint16_t flow, std::uint16_t exit)
{
    const std::uint16_t step = Run.Flows[flow].At;
    LogicGraphRecord went = DoneBy(Run.Flows[flow], LogicGraphDid::WentOn);
    went.Exit = exit;
    Record(std::move(went));
    GoOn(flow, step, Run.StepOf(step).Exits[exit]);
}

void LogicGraphTick::GoTo(std::uint16_t flow, std::uint16_t state)
{
    LogicFlow& leaving = Run.Flows[flow];
    leaving.Is = FlowStatus::Leaving;
    leaving.GoesTo = state;
    if (Run.Parts[leaving.Part].Changed != Host.Now())
        ChangeState(leaving.Part, state, leaving.Instigator);
}

void LogicGraphTick::EndFlow(std::uint16_t flow)
{
    const LogicFlow ended = std::exchange(Run.Flows[flow], LogicFlow{});
    ++Run.Changes;
    Holding.PassOn(flow, ended.Parent);
    if (ended.Parent != kNoLogicFlow)
        BranchEnded(ended.Parent, ended.Branch);
}

void LogicGraphTick::Cancel(std::uint16_t flow, LogicFlowStopped why)
{
    // One that is leaving ends what it is in by a step of its own.
    if (const LogicFlow& ended = Run.Flows[flow]; ended.Is != FlowStatus::Leaving && ended.At != kNoLogicStep)
    {
        LogicGraphRecord stopped = DoneBy(ended, LogicGraphDid::FlowStopped);
        stopped.Stopped = why;
        Record(std::move(stopped));
    }
    for (std::uint16_t child = 0; child < Run.Flows.size(); ++child)
        if (Run.Flows[child].Is != FlowStatus::Free && Run.Flows[child].Parent == flow)
            Cancel(child, why);
    for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
    {
        if (Run.Parts[part].Is != PartStatus::Running || Run.Parts[part].RunBy != flow)
            continue;
        CancelFlowsOf(part, why);
        Holding.MarkPart(part);
        StopPart(part, why);
    }
    Holding.MarkFlow(flow);
    Run.Flows[flow] = LogicFlow{};
}

void LogicGraphTick::CancelFlowsOf(std::uint16_t part, LogicFlowStopped why)
{
    for (std::uint16_t flow = 0; flow < Run.Flows.size(); ++flow)
        if (Run.Flows[flow].Is != FlowStatus::Free && Run.Flows[flow].Part == part
            && Run.Flows[flow].Parent == kNoLogicFlow)
            Cancel(flow, why);
}

void LogicGraphTick::Keep(std::uint16_t flow, std::uint16_t step)
{
    ++Steps;
    ++Run.Changes;
    Run.Flows[flow].At = step;
    switch (Run.StepOf(step).Kind->Part)
    {
    case LogicStepPart::Hold: return Hold(flow, step);
    case LogicStepPart::Wait: return BeginToWait(flow);
    case LogicStepPart::Join: return Join(flow);
    case LogicStepPart::RunGraph: return RunGraph(flow);
    case LogicStepPart::Start:
    case LogicStepPart::Act:
    case LogicStepPart::Finish: break;
    }
    assert(false && "only a step that holds, waits or joins needs its flow kept");
}

void LogicGraphTick::Hold(std::uint16_t flow, std::uint16_t step)
{
    const bool failed = Holding.TakeForFlow(step, flow) == LogicHold::Status::Failed;
    LeaveStep(flow, failed ? 1 : 0);
}

std::uint64_t LogicGraphTick::TicksOf(const CompiledLogicWait& wait, LogicPlace place)
{
    const LogicGraphMemory memory(Run, Host.Entities, place);
    const AuthoredReadContext context = LogicReadContext(Host, memory);
    AuthoredValue from;
    AuthoredValue to;
    double shortest = 0.0;
    double longest = 0.0;
    if (!Scratch.Evaluator.Read(wait.Time->From, context, from) || !Scratch.Evaluator.Read(wait.Time->To, context, to)
        || !from.TryGetNumber(shortest) || !to.TryGetNumber(longest))
        return 1;
    const double seconds = longest > shortest ? shortest + (longest - shortest) * Run.Choices.Draw() : shortest;
    return std::max<std::uint64_t>(TicksToCover(seconds, Host.TickSeconds), 1);
}

void LogicGraphTick::BeginToWait(std::uint16_t flow)
{
    LogicFlow& waiting = Run.Flows[flow];
    const CompiledLogicWait& wait = LogicBodyOf<CompiledLogicWait>(Run.StepOf(waiting.At));
    waiting.Is = FlowStatus::Waiting;
    waiting.Since = Host.Now();
    waiting.After = Acting;
    waiting.Until = wait.Time ? Run.Now + TicksOf(wait, PlaceOf(waiting)) : 0;
    Record(DoneBy(waiting, LogicGraphDid::BeganToWait));
}

void LogicGraphTick::FillSlot(std::uint16_t flow, const CompiledLogicSlot& slot)
{
    const LogicPlace place = PlaceOf(Run.Flows[flow]);
    const CompiledGraphStep& step = LogicBodyOf<CompiledGraphStep>(Run.StepOf(Run.Flows[flow].At));
    const auto fill = std::ranges::find(step.Slots, slot.Input, &CompiledLogicSlotFill::Input);
    const LogicGraphMemory memory(Run, Host.Entities, place);
    AuthoredValue given;
    const bool filled = fill != step.Slots.end()
        && Scratch.Evaluator.ReadToKeep(fill->Value, LogicReadContext(Host, memory), given).Value != nullptr;
    const std::uint32_t at = Run.Graph->Table.PlaceOf(slot.Input, place.Frame, place.Instance);
    if (!filled)
        return ForgetLogicValue(Run, slot.Field, at);
    NameEntitiesByIdentity(Host.Entities, given);
    Run.Values[at] = std::move(given);
}

void LogicGraphTick::RunGraph(std::uint16_t flow)
{
    LogicFlow& running = Run.Flows[flow];
    const CompiledGraphStep& step = LogicBodyOf<CompiledGraphStep>(Run.StepOf(running.At));
    const CompiledLogicGraphPart& graph = Run.Graph->Parts[step.Part];
    const std::uint16_t part = static_cast<std::uint16_t>(graph.FirstRun + running.Instance);
    if (Run.Parts[part].Is == PartStatus::Running)
    {
        Record(DoneBy(running, LogicGraphDid::FoundItRunning));
        return EndFlow(flow);
    }
    running.Is = FlowStatus::Joining;
    Record(DoneBy(running, LogicGraphDid::BeganToWait));
    for (const CompiledLogicSlot& slot : graph.Slots)
        FillSlot(flow, slot);
    StartPart(part, flow, running.Instigator);
}

void LogicGraphTick::StartBranch(std::uint16_t flow, std::uint16_t branch, std::uint16_t instance)
{
    LogicFlow& joining = Run.Flows[flow];
    const CompiledLogicStep& step = Run.StepOf(joining.At);
    LogicGraphRecord started = DoneBy(joining, LogicGraphDid::StartedBranch);
    started.Exit = LogicBodyOf<CompiledLogicJoin>(step).Branches[branch].Starts;
    ++joining.Children;
    Begin({ .At = step.Exits[started.Exit], .Part = joining.Part, .Instance = instance, .Parent = flow,
            .Branch = branch, .Instigator = joining.Instigator });
    Record(std::move(started));
}

void LogicGraphTick::Join(std::uint16_t flow)
{
    LogicFlow& joining = Run.Flows[flow];
    joining.Is = FlowStatus::Joining;
    Record(DoneBy(joining, LogicGraphDid::BeganToWait));
    joining.Children = 0;
    joining.ListAt = 0;
    const CompiledLogicJoin& join = LogicBodyOf<CompiledLogicJoin>(Run.StepOf(joining.At));
    if (join.Join == LogicJoin::Each)
        JoinList(flow, join);
    else
        for (std::size_t branch = 0; branch < join.Branches.size(); ++branch)
            StartBranch(flow, static_cast<std::uint16_t>(branch), joining.Instance);
}

void LogicGraphTick::JoinList(std::uint16_t flow, const CompiledLogicJoin& join)
{
    const LogicPlace place = PlaceOf(Run.Flows[flow]);
    const std::span<const AuthoredValue> list =
        Run.Values[Run.Graph->Table.PlaceOf(join.List, place.Frame, place.Instance)].Children();
    Run.Flows[flow].List.assign(list.begin(), list.end());
    while (StartNextInList(flow, join) && join.Together)
        ;
    if (Run.Flows[flow].Children == 0)
        LeaveStep(flow, join.Branches.front().Then);
}

bool LogicGraphTick::StartNextInList(std::uint16_t flow, const CompiledLogicJoin& join)
{
    LogicFlow& joining = Run.Flows[flow];
    const CompiledLogicSteps& table = Run.Graph->Table;
    const LogicPlace place = PlaceOf(joining);
    const std::uint16_t frame = table.Inputs[join.Item].Frame;
    const bool ofItsOwn = frame != place.Frame;
    if (joining.ListAt >= joining.List.size() || (ofItsOwn && joining.ListAt >= table.Frames[frame].Copies))
        return false;
    const std::uint16_t instance = static_cast<std::uint16_t>(
        ofItsOwn ? joining.Instance * table.Frames[frame].Copies + joining.ListAt : joining.Instance);
    Run.Values[table.PlaceOf(join.Item, frame, instance)] = AuthoredValue(joining.List[joining.ListAt]);
    ++joining.ListAt;
    StartBranch(flow, 0, instance);
    return true;
}

void LogicGraphTick::BranchEnded(std::uint16_t flow, std::uint16_t branch)
{
    LogicFlow& joining = Run.Flows[flow];
    const CompiledLogicJoin& join = LogicBodyOf<CompiledLogicJoin>(Run.StepOf(joining.At));
    --joining.Children;
    if (join.Join == LogicJoin::First)
    {
        for (std::uint16_t other = 0; other < Run.Flows.size(); ++other)
            if (Run.Flows[other].Is != FlowStatus::Free && Run.Flows[other].Parent == flow)
                Cancel(other, LogicFlowStopped::AnotherWasFirst);
        Holding.LetGo();
        joining.Children = 0;
    }
    if (join.Join == LogicJoin::Each && !join.Together && StartNextInList(flow, join))
        return;
    if (joining.Children == 0)
        LeaveStep(flow, join.Branches[branch].Then);
}

void LogicGraphTick::HearEvents()
{
    for (std::size_t i = 0; i < Run.Arrived && !IsOver(); ++i)
    {
        // Its own: what it leads to may announce, which grows the list it is in.
        const LogicHeardEvent heard = Run.Inbox[i];
        if (heard.Tick >= Host.Now())
            continue;
        Hear(heard);
    }
    Acting = kNoLogicEvent;
}

// One at a time and to its end, so that two in one tick are both counted by a flow that counts them.
void LogicGraphTick::Hear(const LogicHeardEvent& heard)
{
    Acting = heard.Serial;
    WakeWaiting(heard);
    for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
        if (Run.Parts[part].Is == PartStatus::Running && heard.Tick >= Run.Parts[part].Entered)
            BeginStarts(part, heard);
    RunReady();
}

void LogicGraphTick::WakeWaiting(const LogicHeardEvent& heard)
{
    const auto listens = [&](const LogicFlow& flow) {
        return flow.Is == FlowStatus::Waiting && (heard.Tick >= flow.Since || heard.Serial > flow.After)
            && LogicBodyOf<CompiledLogicWait>(Run.StepOf(flow.At)).Heard.Event.IsValid();
    };
    std::uint64_t last = 0;
    for (std::uint16_t flow = EarliestFlow(Run.Flows, listens); flow != kNoLogicFlow;
         flow = EarliestFlow(Run.Flows, listens, last))
    {
        last = Run.Flows[flow].Order;
        const CompiledHeardEvent& event = LogicBodyOf<CompiledLogicWait>(Run.StepOf(Run.Flows[flow].At)).Heard;
        if (!Takes(event, heard, PlaceOf(Run.Flows[flow]), DoneBy(Run.Flows[flow], LogicGraphDid::TurnedEventAway)))
            continue;
        Hearing.Keep(event, heard, PlaceOf(Run.Flows[flow]));
        LeaveStep(flow, 0);
    }
}

std::uint16_t LogicGraphTick::FlowBegunAt(std::uint16_t part, std::uint16_t step) const
{
    return EarliestFlow(Run.Flows, [&](const LogicFlow& flow) { return flow.Part == part && flow.Began == step; });
}

bool LogicGraphTick::Takes(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place,
                           LogicGraphRecord listener)
{
    const std::optional<ConditionsSettled> judged = Hearing.Judge(listens, heard, place);
    if (!judged || !judged->By)
        return judged.has_value();
    listener.Condition = static_cast<std::uint16_t>(*judged->By);
    listener.Said = judged->Answer;
    Record(std::move(listener));
    return false;
}

void LogicGraphTick::BeginStarts(std::uint16_t part, const LogicHeardEvent& heard)
{
    const CompiledLogicState& state = Run.StateOf(Run.Parts[part]);
    for (std::uint16_t step = state.FirstStep; step < state.FirstHold; ++step)
        if (Run.StepOf(step).Kind->Part == LogicStepPart::Start)
            BeginStart(part, step, heard);
}

void LogicGraphTick::BeginStart(std::uint16_t part, std::uint16_t step, const LogicHeardEvent& heard)
{
    const CompiledLogicStart& start = LogicBodyOf<CompiledLogicStart>(Run.StepOf(step));
    const LogicPlace place = PlaceOf(Run.Parts[part]);
    const std::uint16_t running = FlowBegunAt(part, step);
    if (start.OnEntering || (running != kNoLogicFlow && !start.Restarts)
        || !Takes(start.Heard, heard, place,
                  { .Did = LogicGraphDid::TurnedEventAway, .Part = Run.Parts[part].Part, .Instance = place.Instance,
                    .Step = step }))
        return;
    if (running != kNoLogicFlow)
    {
        Cancel(running, LogicFlowStopped::BeganAgain);
        Holding.LetGo();
    }
    Hearing.Keep(start.Heard, heard, place);
    BeginAt(step, part, Hearing.InstigatorOf(start.Heard, heard));
}

std::optional<std::uint16_t> LogicGraphTick::ExitOf(const LogicFlow& flow, const CompiledLogicWait& wait)
{
    const LogicPlace place = PlaceOf(flow);
    if (wait.Time)
        return Run.Now >= flow.Until ? std::optional<std::uint16_t>(0) : std::nullopt;
    if (wait.Hold != kNoLogicStep)
    {
        const LogicHold::Status status = Holding.HoldOf(wait.Hold, place).Is;
        if (status == LogicHold::Status::Completed)
            return 0;
        return status == LogicHold::Status::Failed ? wait.FailedExit : std::nullopt;
    }
    if (wait.Heard.Event.IsValid())
        return std::nullopt;
    const LogicGraphMemory memory(Run, Host.Entities, place);
    const ConditionAnswer answer =
        Scratch.Evaluator.AnswerAll(Run.Graph->Table.Conditions, wait.Until, LogicReadContext(Host, memory));
    return answer == ConditionAnswer::Yes ? std::optional<std::uint16_t>(0) : std::nullopt;
}

// In the order the flows began, each run on before the next is asked: a later one sees what it changed.
void LogicGraphTick::GoOnFromWaits()
{
    const auto waited = [&](const LogicFlow& flow) { return flow.Is == FlowStatus::Waiting && flow.Since < Host.Now(); };
    std::uint64_t last = 0;
    while (!IsOver())
    {
        const std::uint16_t flow = EarliestFlow(Run.Flows, waited, last);
        if (flow == kNoLogicFlow)
            return;
        last = Run.Flows[flow].Order;
        const std::optional<std::uint16_t> exit =
            ExitOf(Run.Flows[flow], LogicBodyOf<CompiledLogicWait>(Run.StepOf(Run.Flows[flow].At)));
        if (!exit)
            continue;
        LeaveStep(flow, *exit);
        RunReady();
    }
}

bool LogicGraphTick::WouldAct(const LogicHeardEvent& heard)
{
    for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
    {
        const LogicPartRun& run = Run.Parts[part];
        if (run.Is != PartStatus::Running)
            continue;
        const CompiledLogicState& state = Run.StateOf(run);
        const auto hears = [&](const CompiledHeardEvent& event) {
            return event.Event.IsValid() && Hearing.Hears(event, heard, PlaceOf(run));
        };
        if (std::ranges::any_of(state.Exits, [&](const CompiledLogicExit& exit) { return hears(exit.Heard); }))
            return true;
        for (std::uint16_t step = state.FirstStep; step < state.FirstHold; ++step)
        {
            if (Run.StepOf(step).Kind->Part != LogicStepPart::Start)
                continue;
            const CompiledLogicStart& start = LogicBodyOf<CompiledLogicStart>(Run.StepOf(step));
            if ((start.Restarts || FlowBegunAt(part, step) == kNoLogicFlow) && hears(start.Heard))
                return true;
        }
    }
    return std::ranges::any_of(Run.Flows, [&](const LogicFlow& flow) {
        if (flow.Is != FlowStatus::Waiting)
            return false;
        const CompiledHeardEvent& event = LogicBodyOf<CompiledLogicWait>(Run.StepOf(flow.At)).Heard;
        return event.Event.IsValid() && Hearing.Hears(event, heard, PlaceOf(flow));
    });
}
