#include <logic/graph/LogicGraphHistory.h>

#include <authored/VerbRegistry.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <format>
#include <string_view>

namespace
{
std::string StepText(const LogicGraphRecord& record)
{
    const CompiledLogicStep& step = record.Graph->Table.Steps[record.Step];
    return step.About.empty() ? step.Key : std::format("{} ({})", step.Key, step.About);
}

std::string RanText(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    const CompiledLogicStep& step = record.Graph->Table.Steps[record.Step];
    const bool stopped = record.Failed && record.Exit == 0 && step.StopsOnFailure;
    const std::uint16_t next = stopped ? kNoLogicStep : step.Exits[record.Exit];
    const std::string_view then =
        next == kNoLogicStep ? std::string_view("its end") : std::string_view(record.Graph->Table.Steps[next].Key);
    if (record.Failed)
        return std::format("{} {}, and went on to {}", StepText(record),
                           DescribeVerbAnswer(verbs, record.Verb, record.Answer), then);
    return std::format("{} ran, and went on to {}", StepText(record), then);
}

std::string HoldFailedText(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    return std::format("{} {}", StepText(record),
                       record.Answer.Accepted() ? std::string("cannot do what it was held for")
                                                : DescribeVerbAnswer(verbs, record.Verb, record.Answer));
}

const CompiledLogicState& StateIn(const LogicGraphRecord& record)
{
    return record.Graph->Parts[record.Part].States[record.State];
}

std::string SettledText(const LogicGraphRecord& record)
{
    return std::format("{} answered {}",
                       LogicConditionName(record.Graph->Table.Conditions[record.Condition], record.ConditionPlace),
                       ConditionAnswerText(record.Said));
}

std::string ConditionText(const LogicGraphRecord& record)
{
    const std::uint16_t next =
        record.Exit != 0 ? record.Graph->Table.Steps[record.Step].Exits[record.Exit] : kNoLogicStep;
    if (next == kNoLogicStep)
        return std::format("{}: {}", StepText(record), SettledText(record));
    return std::format("{} may not go on to {}: {}", StepText(record), record.Graph->Table.Steps[next].Key,
                       SettledText(record));
}

std::string TurnedAwayText(const LogicGraphRecord& record)
{
    const std::string listener = record.Step != kNoLogicStep
        ? StepText(record)
        : std::format("exit '{}' of state {}", StateIn(record).Exits[record.Exit].Key, StateIn(record).Key);
    return std::format("{} turned its event away: {}", listener, SettledText(record));
}

std::string WentOnText(const LogicGraphRecord& record)
{
    const CompiledLogicWait& wait = LogicBodyOf<CompiledLogicWait>(record.Graph->Table.Steps[record.Step]);
    if (wait.Time)
        return std::format("{} waited long enough", StepText(record));
    if (wait.Heard.Event.IsValid())
        return std::format("{} heard what it waited for", StepText(record));
    if (wait.Hold != kNoLogicStep)
        return std::format("{} saw {} {}", StepText(record), record.Graph->Table.Steps[wait.Hold].Key,
                           wait.FailedExit == record.Exit ? "fail" : "complete");
    return std::format("{} saw its conditions hold", StepText(record));
}

std::string_view StoppedText(LogicFlowStopped stopped)
{
    switch (stopped)
    {
    case LogicFlowStopped::StateLeft: return "its state was left";
    case LogicFlowStopped::GraphEnded: return "its graph ended";
    case LogicFlowStopped::AnotherWasFirst: return "another was first";
    case LogicFlowStopped::BeganAgain: return "it began again";
    case LogicFlowStopped::GraphStopped: return "the graph was stopped";
    }
    return {};
}

const std::string& SlotIn(const LogicGraphRecord& record)
{
    return record.Graph->Parts[record.Part].Slots[record.Exit].Key;
}

// What became of one step.
std::string DescribeStepRecord(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    switch (record.Did)
    {
    case LogicGraphDid::RanStep: return RanText(record, verbs);
    case LogicGraphDid::ConditionSettled: return ConditionText(record);
    case LogicGraphDid::BeganToWait: return std::format("{} began to wait", StepText(record));
    case LogicGraphDid::WentOn: return WentOnText(record);
    case LogicGraphDid::FlowStopped:
        return std::format("{} was stopped: {}", StepText(record), StoppedText(record.Stopped));
    case LogicGraphDid::FoundItRunning:
        return std::format("{} was still running, and the flow that came to it ended", StepText(record));
    case LogicGraphDid::HoldCompleted: return std::format("{} completed what it holds", StepText(record));
    case LogicGraphDid::HoldFailed: return HoldFailedText(record, verbs);
    default: return {};
    }
}
} // namespace

std::string LogicConditionName(const CompiledAuthoredCondition& condition, std::size_t place)
{
    return condition.Key.empty() ? std::format("condition {}", place + 1) : condition.Key;
}

std::string_view ConditionAnswerText(ConditionAnswer answer)
{
    switch (answer)
    {
    case ConditionAnswer::Yes: return "yes";
    case ConditionAnswer::No: return "no";
    case ConditionAnswer::NotKnown: return "not known";
    }
    return {};
}

std::string DescribeLogicGraphRecord(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    switch (record.Did)
    {
    case LogicGraphDid::Started: return "started";
    case LogicGraphDid::CameBack: return "goes on from where it was";
    case LogicGraphDid::EnteredState: return std::format("entered state {}", StateIn(record).Key);
    case LogicGraphDid::LeftState:
        return std::format("left state {} by exit '{}'", StateIn(record).Key, StateIn(record).Exits[record.Exit].Key);
    case LogicGraphDid::TurnedEventAway: return TurnedAwayText(record);
    case LogicGraphDid::SlotEmpty: return std::format("slot '{}' is not given", SlotIn(record));
    case LogicGraphDid::SlotOverfull: return std::format("slot '{}' is given more than it takes", SlotIn(record));
    case LogicGraphDid::Ended: return "ended";
    case LogicGraphDid::PutOff: return "was put off to the next tick";
    default: return DescribeStepRecord(record, verbs);
    }
}
