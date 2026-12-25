#include "LogicGraphWire.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace
{
using FlowStatus = LogicFlow::Status;
using HoldStatus = LogicHold::Status;
using PartStatus = LogicPartRun::Status;

// Longer than this and a value is untold, so that one cannot crowd out the rest.
constexpr std::size_t kMostValueBytes = 2048;

struct ToldPart
{
    std::uint16_t At = 0;
    std::uint16_t State = 0;
};

struct ToldFlow
{
    std::uint16_t At = 0;
    std::uint16_t Is = 0;
    std::uint16_t Step = 0;
    std::uint16_t Part = 0;
    std::uint16_t Instance = 0;
    std::uint16_t Began = 0;
    std::uint16_t Children = 0;
    // The authority's tick at which a wait for a time is over.
    std::uint64_t Until = 0;
};

struct ToldHold
{
    std::uint16_t At = 0;
    std::uint16_t Is = 0;
    std::uint16_t Step = 0;
    std::uint16_t Part = 0;
    std::uint16_t Instance = 0;
};

// Each form's fields in the order they travel, for the writer and the reader alike.
template<typename Each>
bool EachField(ToldPart& part, Each&& each)
{
    return each(part.At) && each(part.State);
}

template<typename Each>
bool EachField(ToldFlow& flow, Each&& each)
{
    return each(flow.At) && each(flow.Is) && each(flow.Step) && each(flow.Part) && each(flow.Instance)
        && each(flow.Began) && each(flow.Children) && each(flow.Until);
}

template<typename Each>
bool EachField(ToldHold& hold, Each&& each)
{
    return each(hold.At) && each(hold.Is) && each(hold.Step) && each(hold.Part) && each(hold.Instance);
}

struct FieldWriter
{
    NetWriter& Out;

    bool operator()(std::uint16_t value) const
    {
        Out.WriteU16(value);
        return true;
    }
    bool operator()(std::uint64_t value) const
    {
        Out.WriteU64(value);
        return true;
    }
};

struct FieldReader
{
    NetReader& In;

    bool operator()(std::uint16_t& value) const { return In.ReadU16(value); }
    bool operator()(std::uint64_t& value) const { return In.ReadU64(value); }
};

template<typename Told>
void WriteTold(NetWriter& out, std::vector<Told> told)
{
    out.WriteU16(static_cast<std::uint16_t>(told.size()));
    for (Told& each : told)
        EachField(each, FieldWriter{ out });
}

// `take` puts one in the run, and answers whether it can be there.
template<typename Told, typename Take>
bool ReadTold(NetReader& in, Take&& take)
{
    std::uint16_t count = 0;
    if (!in.ReadU16(count))
        return false;
    for (std::uint16_t i = 0; i < count; ++i)
        if (Told told; !EachField(told, FieldReader{ in }) || !take(told))
            return false;
    return true;
}

std::vector<ToldPart> RunningParts(const LogicGraphRun& run)
{
    std::vector<ToldPart> told;
    for (std::size_t i = 0; i < run.Parts.size(); ++i)
        if (run.Parts[i].Is == PartStatus::Running)
            told.push_back({ .At = static_cast<std::uint16_t>(i), .State = run.Parts[i].State });
    return told;
}

std::vector<ToldFlow> KeptFlows(const LogicGraphRun& run, std::uint64_t tick)
{
    std::vector<ToldFlow> told;
    for (std::size_t i = 0; i < run.Flows.size(); ++i)
        if (const LogicFlow& flow = run.Flows[i]; flow.Is != FlowStatus::Free && flow.Is != FlowStatus::Ready)
            told.push_back({ .At = static_cast<std::uint16_t>(i),
                             .Is = static_cast<std::uint16_t>(flow.Is),
                             .Step = flow.At,
                             .Part = flow.Part,
                             .Instance = flow.Instance,
                             .Began = flow.Began,
                             .Children = flow.Children,
                             .Until = tick + flow.Until - std::min(flow.Until, run.Now) });
    return told;
}

std::vector<ToldHold> TakenHolds(const LogicGraphRun& run)
{
    std::vector<ToldHold> told;
    for (std::size_t i = 0; i < run.Holds.size(); ++i)
        if (const LogicHold& hold = run.Holds[i]; hold.Is != HoldStatus::Free)
            told.push_back({ .At = static_cast<std::uint16_t>(i),
                             .Is = static_cast<std::uint16_t>(hold.Is),
                             .Step = hold.Step,
                             .Part = hold.Part,
                             .Instance = hold.Instance });
    return told;
}

std::uint32_t SelfPlace(const LogicGraphRun& run)
{
    return run.Graph->Table.Inputs[kLogicSelfInput].First;
}

NetEncodeResult WriteValues(const LogicGraphRun& run, const NetWireNames& names, NetWriter& out)
{
    const auto isTold = [&](std::uint32_t at) { return at != SelfPlace(run) && !run.Values[at].IsNone(); };
    std::uint32_t count = 0;
    for (std::uint32_t at = 0; at < run.Values.size(); ++at)
        count += isTold(at) ? 1 : 0;
    out.WriteU32(count);
    std::array<std::byte, kMostValueBytes> scratch;
    for (std::uint32_t at = 0; at < run.Values.size() && !out.Overflowed(); ++at)
    {
        if (!isTold(at))
            continue;
        NetWriter value(scratch);
        const NetEncodeResult wrote = NetWriteAuthoredValue(value, names, run.Values[at], false);
        if (wrote == NetEncodeResult::Unnamed)
            return wrote;
        const bool untold = wrote != NetEncodeResult::Ok || value.Overflowed();
        out.WriteU32(at);
        out.WriteBytes(untold ? std::span<const std::byte>{} : value.Written(), kMostValueBytes);
    }
    return NetEncodeResult::Ok;
}

bool TakePart(LogicGraphRun& run, const ToldPart& told)
{
    if (told.At >= run.Parts.size() || told.State >= run.PartOf(run.Parts[told.At]).States.size())
        return false;
    run.Parts[told.At].Is = PartStatus::Running;
    run.Parts[told.At].State = told.State;
    return true;
}

bool IsKeptAt(FlowStatus status, LogicStepPart part)
{
    switch (status)
    {
    case FlowStatus::Waiting: return part == LogicStepPart::Wait;
    case FlowStatus::Joining: return part == LogicStepPart::Join || part == LogicStepPart::RunGraph;
    case FlowStatus::Leaving: return true;
    case FlowStatus::Free:
    case FlowStatus::Ready: break;
    }
    return false;
}

bool IsInstanceOf(const LogicGraphRun& run, std::uint16_t step, std::uint16_t instance)
{
    return instance < run.Graph->Table.Frames[run.StepOf(step).Frame].Instances;
}

bool TakeFlow(LogicGraphRun& run, const ToldFlow& told)
{
    const std::vector<CompiledLogicStep>& steps = run.Graph->Table.Steps;
    const auto status = static_cast<FlowStatus>(told.Is);
    if (told.At >= run.Flows.size() || told.Is > static_cast<std::uint16_t>(FlowStatus::Leaving)
        || told.Step >= steps.size() || told.Part >= run.Parts.size() || !IsInstanceOf(run, told.Step, told.Instance)
        || steps[told.Step].Body == nullptr || !IsKeptAt(status, steps[told.Step].Kind->Part))
        return false;
    run.Flows[told.At] = { .Is = status,
                           .At = told.Step,
                           .Began = told.Began,
                           .Part = told.Part,
                           .Instance = told.Instance,
                           .Children = told.Children,
                           .Order = told.At + 1u,
                           .Until = told.Until };
    return true;
}

bool TakeHold(LogicGraphRun& run, const ToldHold& told)
{
    const std::vector<CompiledLogicStep>& steps = run.Graph->Table.Steps;
    if (told.At >= run.Holds.size() || told.Is > static_cast<std::uint16_t>(HoldStatus::Failed)
        || told.Step >= steps.size() || told.Part >= run.Parts.size() || !IsInstanceOf(run, told.Step, told.Instance)
        || steps[told.Step].Kind->Part != LogicStepPart::Hold)
        return false;
    LogicHold& hold = run.Holds[told.At];
    hold.Is = static_cast<HoldStatus>(told.Is);
    hold.Step = told.Step;
    hold.Part = told.Part;
    hold.Instance = told.Instance;
    return true;
}

bool ReadValue(std::span<const std::byte> bytes, const NetWireNames& names, std::uint32_t at, LogicGraphRun& run)
{
    NetReader reader(bytes);
    AuthoredValue value;
    const NetDecodeResult read = bytes.empty() ? NetDecodeResult::Unknown : NetReadAuthoredValue(reader, names, value);
    if (read == NetDecodeResult::Malformed || !reader.AtEnd())
        return false;
    if (read == NetDecodeResult::Unknown)
        run.Untold.push_back(at);
    else
        run.Values[at] = std::move(value);
    return true;
}

bool ReadValues(NetReader& in, const NetWireNames& names, LogicGraphRun& run)
{
    std::uint32_t count = 0;
    if (!in.ReadU32(count))
        return false;
    std::vector<std::byte> bytes;
    std::uint32_t next = 0;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::uint32_t at = 0;
        if (!in.ReadU32(at) || at < next || at >= run.Values.size() || at == SelfPlace(run)
            || !in.ReadBytes(bytes, kMostValueBytes) || !ReadValue(bytes, names, at, run))
            return false;
        next = at + 1;
    }
    return true;
}
} // namespace

NetEncodeResult WriteLogicGraphRun(const LogicGraphRun& run, std::uint64_t tick, const NetWireNames& names, NetWriter& out)
{
    out.WriteU64(run.Graph->Digest);
    out.WriteU8(run.HasEnded() ? 1 : 0);
    WriteTold(out, RunningParts(run));
    WriteTold(out, KeptFlows(run, tick));
    WriteTold(out, TakenHolds(run));
    const NetEncodeResult wrote = WriteValues(run, names, out);
    return wrote == NetEncodeResult::Ok && out.Overflowed() ? NetEncodeResult::Unsendable : wrote;
}

LogicGraphToldAs ReadLogicGraphRun(NetReader& in, const NetWireNames& names, LogicGraphRun& run)
{
    std::uint64_t digest = 0;
    std::uint8_t ended = 0;
    if (!in.ReadU64(digest))
        return LogicGraphToldAs::Malformed;
    if (digest != run.Graph->Digest)
        return LogicGraphToldAs::OfAnotherCompile;
    const bool read = in.ReadU8(ended) && ended <= 1
        && ReadTold<ToldPart>(in, [&](const ToldPart& told) { return TakePart(run, told); })
        && ReadTold<ToldFlow>(in, [&](const ToldFlow& told) { return TakeFlow(run, told); })
        && ReadTold<ToldHold>(in, [&](const ToldHold& told) { return TakeHold(run, told); })
        && ReadValues(in, names, run) && in.AtEnd();
    if (!read)
        return LogicGraphToldAs::Malformed;
    if (ended != 0)
        run.Parts.front().Is = PartStatus::Ended;
    return LogicGraphToldAs::Read;
}
