#include <logic/graph/LogicGraphHistory.h>

#include "LogicGraphPaths.h"

#include <authored/VerbRegistry.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <format>
#include <string_view>

namespace
{
// Which of a list it was for, at each list around it: " #2", or nothing outside one.
std::string InstanceText(const LogicGraphRecord& record, std::uint16_t frame)
{
    std::string text;
    for (const std::uint16_t place : LogicListPlaces(record.Graph->Table, frame, record.Instance))
        text += std::format(" #{}", place + 1);
    return text;
}

const CompiledLogicStep& StepOf(const LogicGraphRecord& record)
{
    return record.Graph->Table.Steps[record.Step];
}

std::string StepText(const LogicGraphRecord& record)
{
    const CompiledLogicStep& step = StepOf(record);
    const std::string of = InstanceText(record, step.Frame);
    return step.About.empty() ? step.Key + of : std::format("{}{} ({})", step.Key, of, step.About);
}

std::string_view LedToText(const LogicGraphRecord& record)
{
    const std::uint16_t next = StepOf(record).Exits[record.Exit];
    return next == kNoLogicStep ? std::string_view("its end") : std::string_view(record.Graph->Table.Steps[next].Key);
}

std::string RanText(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    const std::string_view then = LogicStepStopped(record) ? std::string_view("its end") : LedToText(record);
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
    return std::format("{} answered {}", LogicConditionName(record.Condition), ConditionAnswerText(record.Said));
}

std::string ConditionText(const LogicGraphRecord& record)
{
    if (record.Exit == 0 || StepOf(record).Exits[record.Exit] == kNoLogicStep)
        return std::format("{}: {}", StepText(record), SettledText(record));
    return std::format("{} may not go on to {}: {}", StepText(record), LedToText(record), SettledText(record));
}

std::string TurnedAwayText(const LogicGraphRecord& record)
{
    const std::string listener = record.Step != kNoLogicStep
        ? StepText(record)
        : std::format("exit '{}' of state {}", StateIn(record).Exits[record.Exit].Key, StateIn(record).Key);
    return std::format("{} turned its event away: {}", listener, SettledText(record));
}

std::string WaitedText(const LogicGraphRecord& record)
{
    const CompiledLogicWait& wait = LogicBodyOf<CompiledLogicWait>(StepOf(record));
    if (wait.Time)
        return std::format("{} waited long enough", StepText(record));
    if (wait.Heard.Event.IsValid())
        return std::format("{} heard what it waited for", StepText(record));
    if (wait.Hold != kNoLogicStep)
        return std::format("{} saw {} {}", StepText(record), record.Graph->Table.Steps[wait.Hold].Key,
                           wait.FailedExit == record.Exit ? "fail" : "complete");
    return std::format("{} saw its conditions hold", StepText(record));
}

std::string_view JoinedText(LogicJoin join)
{
    switch (join)
    {
    case LogicJoin::First: return "saw the first of what it began end";
    case LogicJoin::Each: return "is through its list";
    case LogicJoin::All:
    case LogicJoin::None: break;
    }
    return "saw everything it began end";
}

std::string BeganToWaitText(const LogicGraphRecord& record)
{
    const std::string step = StepText(record);
    switch (StepOf(record).Kind->Part)
    {
    case LogicStepPart::Join: return std::format("{} waits for what it begins", step);
    case LogicStepPart::RunGraph: return std::format("{} {} its graph", step, record.Already ? "runs" : "started");
    default: return std::format("{} {}", step, record.Already ? "is waiting" : "began to wait");
    }
}

std::string WentOnText(const LogicGraphRecord& record)
{
    const CompiledLogicStep& step = StepOf(record);
    switch (step.Kind->Part)
    {
    case LogicStepPart::Join:
        return std::format("{} {}", StepText(record), JoinedText(LogicBodyOf<CompiledLogicJoin>(step).Join));
    case LogicStepPart::RunGraph: return std::format("{} saw its graph end", StepText(record));
    case LogicStepPart::Hold: return std::format("{} went on to {}", StepText(record), LedToText(record));
    default: return WaitedText(record);
    }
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

std::string HoldText(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    const std::string step = StepText(record);
    switch (record.Did)
    {
    case LogicGraphDid::HoldTaken: return std::format("{} {}", step, record.Already ? "is held" : "took hold");
    case LogicGraphDid::HoldWaits: return std::format("{} waits to take hold", step);
    case LogicGraphDid::HoldCompleted: return std::format("{} completed what it holds", step);
    case LogicGraphDid::HoldFailed: return HoldFailedText(record, verbs);
    case LogicGraphDid::HoldPassedOn: return std::format("{} is held on in the next state", step);
    case LogicGraphDid::HoldReleased: return std::format("{} is held no more", step);
    default: return {};
    }
}

// What became of one step.
std::string DescribeStepRecord(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    switch (record.Did)
    {
    case LogicGraphDid::RanStep: return RanText(record, verbs);
    case LogicGraphDid::ConditionSettled: return ConditionText(record);
    case LogicGraphDid::BeganFlow: return std::format("{} began", StepText(record));
    case LogicGraphDid::StartedBranch: return std::format("{} began {}", StepText(record), LedToText(record));
    case LogicGraphDid::BeganToWait: return BeganToWaitText(record);
    case LogicGraphDid::WentOn: return WentOnText(record);
    case LogicGraphDid::FlowStopped:
        return std::format("{} was stopped: {}", StepText(record), StoppedText(record.Stopped));
    case LogicGraphDid::FoundItRunning:
        return std::format("{} was still running, and the flow that came to it ended", StepText(record));
    default: return HoldText(record, verbs);
    }
}

std::string EnteredText(const LogicGraphRecord& record)
{
    const CompiledLogicGraphPart& part = record.Graph->Parts[record.Part];
    return std::format("{} state {}{}", record.Already ? "is in" : "entered", StateIn(record).Key,
                       InstanceText(record, part.Frame));
}

// The graph itself has no name of its own to say; one that a step runs goes by that step.
std::string PartText(const LogicGraphRecord& record, std::string_view did)
{
    const CompiledLogicGraphPart& part = record.Graph->Parts[record.Part];
    if (part.RunBy == kNoLogicStep)
        return std::string(did);
    return std::format("the graph of {}{} {}", record.Graph->Table.Steps[part.RunBy].Key,
                       InstanceText(record, part.Frame), did);
}

std::string StoppedPartText(const LogicGraphRecord& record)
{
    return record.Part == 0 ? std::string("was stopped")
                            : PartText(record, std::format("was stopped: {}", StoppedText(record.Stopped)));
}
} // namespace

bool LogicStepStopped(const LogicGraphRecord& record)
{
    return record.Failed && record.Exit == 0 && StepOf(record).StopsOnFailure;
}

std::string LogicConditionName(std::size_t place)
{
    return std::format("condition {}", place + 1);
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
    case LogicGraphDid::Stopped: return StoppedPartText(record);
    case LogicGraphDid::EnteredState: return EnteredText(record);
    case LogicGraphDid::LeftState:
        return std::format("left state {} by exit '{}'", StateIn(record).Key, StateIn(record).Exits[record.Exit].Key);
    case LogicGraphDid::TurnedEventAway: return TurnedAwayText(record);
    case LogicGraphDid::SlotEmpty: return std::format("slot '{}' is not given", SlotIn(record));
    case LogicGraphDid::SlotOverfull: return std::format("slot '{}' is given more than it takes", SlotIn(record));
    case LogicGraphDid::Ended: return PartText(record, "ended");
    case LogicGraphDid::PutOff: return "was put off to the next tick";
    default: return DescribeStepRecord(record, verbs);
    }
}
