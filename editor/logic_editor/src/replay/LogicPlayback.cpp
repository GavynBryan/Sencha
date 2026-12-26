#include "replay/LogicPlayback.h"

#include <logic/graph/LogicGraphRecording.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
bool Begins(LogicGraphDid did)
{
    return did == LogicGraphDid::EnteredState || did == LogicGraphDid::LeftState || did == LogicGraphDid::BeganFlow
        || did == LogicGraphDid::RanStep || did == LogicGraphDid::BeganToWait || did == LogicGraphDid::HoldTaken;
}

bool TakesItsWire(LogicGraphDid did)
{
    return did == LogicGraphDid::RanStep || did == LogicGraphDid::WentOn || did == LogicGraphDid::StartedBranch;
}

const JsonValue* MemberOf(const PlayRecord& record, std::string_view name)
{
    const auto found =
        std::ranges::find(record.More, name, [](const auto& member) { return std::string_view(member.first); });
    return found != record.More.end() ? &found->second : nullptr;
}

bool IsTrue(const JsonValue* value)
{
    return value != nullptr && value->IsBool() && value->AsBool();
}

std::vector<std::uint16_t> PlacesOf(const JsonValue* value)
{
    std::vector<std::uint16_t> places;
    if (value != nullptr && value->IsArray())
        for (const JsonValue& place : value->AsArray())
            if (place.IsNumber() && place.AsNumber() >= 0.0 && place.AsNumber() <= 65535.0)
                places.push_back(static_cast<std::uint16_t>(place.AsNumber()));
    return places;
}

void Add(std::vector<std::vector<std::uint16_t>>& standing, const std::vector<std::uint16_t>& each)
{
    if (std::ranges::find(standing, each) == standing.end())
        standing.push_back(each);
}

void MoveStanding(LogicPartPlayed& part, LogicGraphDid did, const std::vector<std::uint16_t>& each)
{
    switch (did)
    {
    case LogicGraphDid::BeganToWait:
    case LogicGraphDid::HoldWaits: Add(part.Waiting, each); return;
    case LogicGraphDid::WentOn:
    case LogicGraphDid::FlowStopped: std::erase(part.Waiting, each); return;
    case LogicGraphDid::HoldTaken:
        std::erase(part.Waiting, each);
        Add(part.Held, each);
        return;
    case LogicGraphDid::HoldCompleted:
    case LogicGraphDid::HoldFailed:
    case LogicGraphDid::HoldPassedOn:
    case LogicGraphDid::HoldReleased:
        std::erase(part.Waiting, each);
        std::erase(part.Held, each);
        return;
    default: return;
    }
}
} // namespace

std::size_t LogicPlayback::PartOf(std::string_view key)
{
    if (key.empty())
        return kNoPart;
    const auto [found, isNew] = Places.try_emplace(std::string(key), Played.size());
    if (isNew)
        Played.push_back({ .Key = std::string(key) });
    return found->second;
}

void LogicPlayback::Read(const PlayRecordingReader& recording, std::uint32_t lane)
{
    const std::vector<PlayRecord>& records = recording.Records();
    for (; Looked < records.size(); ++Looked)
    {
        const PlayRecord& record = records[Looked];
        const std::optional<LogicGraphDid> did =
            record.Lane == lane ? LogicGraphDidNamed(record.Did) : std::nullopt;
        if (!did)
            continue;
        const std::string_view at = record.At;
        const std::size_t outlet = at.find('#');
        All.push_back({ .Tick = record.Tick,
                        .Record = Looked,
                        .Did = *did,
                        .Part = PartOf(at.substr(0, outlet)),
                        .Wire = outlet != std::string_view::npos ? PartOf(at) : kNoPart,
                        .Already = IsTrue(MemberOf(record, LogicGraphRecordMember::kAlready)),
                        .Failed = IsTrue(MemberOf(record, LogicGraphRecordMember::kFailed)),
                        .Each = PlacesOf(MemberOf(record, LogicGraphRecordMember::kEach)) });
    }
}

bool LogicPlayback::GoTo(std::uint64_t tick)
{
    const std::size_t to = static_cast<std::size_t>(
        std::ranges::upper_bound(All, tick, {}, &Happening::Tick) - All.begin());
    if (to == Next)
        return false;
    if (to < Next)
        Rewind();
    while (Next < to)
        Take(All[Next++]);
    return true;
}

void LogicPlayback::Rewind()
{
    for (LogicPartPlayed& part : Played)
        part = { .Key = std::move(part.Key) };
    Next = 0;
    Is = Status::NotStarted;
    InState = kNoPart;
    LatestTick = 0;
}

void LogicPlayback::ForgetStanding()
{
    InState = kNoPart;
    for (LogicPartPlayed& part : Played)
    {
        part.Waiting.clear();
        part.Held.clear();
    }
}

void LogicPlayback::Take(const Happening& happening)
{
    LatestTick = happening.Tick;
    if (happening.Did == LogicGraphDid::Ended || happening.Did == LogicGraphDid::Stopped)
    {
        ForgetStanding();
        Is = happening.Did == LogicGraphDid::Ended ? Status::Ended : Status::Stopped;
        return;
    }
    Is = Status::Running;
    if (happening.Did == LogicGraphDid::Started || happening.Did == LogicGraphDid::CameBack)
        ForgetStanding();
    if (happening.Part == kNoPart)
        return;
    LogicPartPlayed& part = Played[happening.Part];
    if (happening.Did == LogicGraphDid::EnteredState)
    {
        InState = happening.Part;
        StateSince = happening.Tick;
    }
    if (happening.Did == LogicGraphDid::LeftState)
        InState = kNoPart;
    MoveStanding(part, happening.Did, happening.Each);
    part.LastTick = happening.Tick;
    part.Times += Begins(happening.Did) && !happening.Already ? 1 : 0;
    part.Failures += happening.Failed ? 1 : 0;
    part.FailedLast = happening.Failed;
    if (happening.Wire == kNoPart || !TakesItsWire(happening.Did))
        return;
    ++Played[happening.Wire].Times;
    Played[happening.Wire].LastTick = happening.Tick;
}

std::string_view LogicPlayback::State() const
{
    return InState != kNoPart ? std::string_view(Played[InState].Key) : std::string_view();
}

const LogicPartPlayed* LogicPlayback::Find(std::string_view key) const
{
    const auto found = Places.find(key);
    return found != Places.end() ? &Played[found->second] : nullptr;
}
