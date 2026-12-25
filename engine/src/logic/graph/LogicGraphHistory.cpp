#include <logic/graph/LogicGraphHistory.h>

#include <authored/VerbRegistry.h>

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

const std::string& SlotIn(const LogicGraphRecord& record)
{
    return record.Graph->Parts[record.Part].Slots[record.Exit].Key;
}
} // namespace

std::string DescribeLogicGraphRecord(const LogicGraphRecord& record, const VerbRegistry& verbs)
{
    switch (record.Did)
    {
    case LogicGraphDid::Started: return "started";
    case LogicGraphDid::CameBack: return "goes on from where it was";
    case LogicGraphDid::EnteredState: return std::format("entered state {}", StateIn(record).Key);
    case LogicGraphDid::RanStep: return RanText(record, verbs);
    case LogicGraphDid::BeganToWait: return std::format("{} began to wait", StepText(record));
    case LogicGraphDid::WentOn: return std::format("{} waited long enough", StepText(record));
    case LogicGraphDid::FoundItRunning:
        return std::format("{} was still running, and the flow that came to it ended", StepText(record));
    case LogicGraphDid::HoldCompleted: return std::format("{} completed what it holds", StepText(record));
    case LogicGraphDid::HoldFailed: return HoldFailedText(record, verbs);
    case LogicGraphDid::LeftState:
        return std::format("left state {} by exit '{}'", StateIn(record).Key, StateIn(record).Exits[record.Exit].Key);
    case LogicGraphDid::SlotEmpty: return std::format("slot '{}' is not given", SlotIn(record));
    case LogicGraphDid::SlotOverfull: return std::format("slot '{}' is given more than it takes", SlotIn(record));
    case LogicGraphDid::Ended: return "ended";
    case LogicGraphDid::PutOff: return "was put off to the next tick";
    }
    return {};
}
