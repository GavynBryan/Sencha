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
        || did == LogicGraphDid::RanStep || did == LogicGraphDid::BeganToWait;
}

bool AnswersAHold(LogicGraphDid did)
{
    return did == LogicGraphDid::HoldTaken || did == LogicGraphDid::HoldWaits || did == LogicGraphDid::HoldFailed;
}

bool TakesItsWire(LogicGraphDid did)
{
    return did == LogicGraphDid::BeganFlow || did == LogicGraphDid::RanStep || did == LogicGraphDid::WentOn
        || did == LogicGraphDid::StartedBranch;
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

using Standing = std::vector<std::vector<std::uint16_t>>;

bool Has(const Standing& standing, const std::vector<std::uint16_t>& each)
{
    return std::ranges::find(standing, each) != standing.end();
}

void Add(Standing& standing, const std::vector<std::uint16_t>& each)
{
    if (!Has(standing, each))
        standing.push_back(each);
}

void MoveStanding(LogicPartPlayed& part, LogicGraphDid did, const std::vector<std::uint16_t>& each)
{
    switch (did)
    {
    case LogicGraphDid::BeganToWait: Add(part.Waiting, each); return;
    case LogicGraphDid::WentOn:
    case LogicGraphDid::FlowStopped: std::erase(part.Waiting, each); return;
    case LogicGraphDid::HoldWaits:
        std::erase(part.NotHeld, each);
        std::erase(part.Held, each);
        Add(part.WaitingToHold, each);
        return;
    case LogicGraphDid::HoldTaken:
        std::erase(part.NotHeld, each);
        std::erase(part.WaitingToHold, each);
        Add(part.Held, each);
        return;
    case LogicGraphDid::HoldCompleted:
    case LogicGraphDid::HoldFailed:
    case LogicGraphDid::HoldPassedOn:
    case LogicGraphDid::HoldReleased:
        std::erase(part.NotHeld, each);
        std::erase(part.WaitingToHold, each);
        std::erase(part.Held, each);
        if (did == LogicGraphDid::HoldFailed)
            Add(part.NotHeld, each);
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
    {
        Played.push_back({ .Key = std::string(key) });
        IsTold.push_back(false);
    }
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
        const Happening& happening = All.back();
        if (happening.Part == kNoPart)
            continue;
        const bool isFirst = std::exchange(IsTold[happening.Part], true) == false;
        Played[happening.Part].BeganUnseen = Played[happening.Part].BeganUnseen || (isFirst && happening.Already);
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
        part = { .Key = std::move(part.Key), .BeganUnseen = part.BeganUnseen };
    Next = 0;
    Ended = false;
    CameBackAt.reset();
    InState = kNoPart;
    StateSince = 0;
    StateEarlier = false;
    LatestTick = 0;
}

void LogicPlayback::ForgetStanding()
{
    for (LogicPartPlayed& part : Played)
    {
        part.Waiting.clear();
        part.WaitingToHold.clear();
        part.Held.clear();
    }
}

void LogicPlayback::MoveState(const Happening& happening)
{
    switch (happening.Did)
    {
    case LogicGraphDid::EnteredState:
        // It was in it all along, through an edit or a save.
        if (happening.Already && InState == happening.Part)
            return;
        InState = happening.Part;
        StateSince = happening.Tick;
        StateEarlier = happening.Already;
        return;
    case LogicGraphDid::LeftState: InState = kNoPart; return;
    case LogicGraphDid::CameBack: CameBackAt = happening.Tick; [[fallthrough]];
    case LogicGraphDid::Started:
        Ended = false;
        ForgetStanding();
        return;
    case LogicGraphDid::Ended:
    case LogicGraphDid::Stopped:
        Ended = happening.Did == LogicGraphDid::Ended;
        InState = kNoPart;
        ForgetStanding();
        return;
    default: return;
    }
}

bool LogicPlayback::BeginsAnew(const Happening& happening) const
{
    const LogicPartPlayed& part = Played[happening.Part];
    const bool isHold = AnswersAHold(happening.Did);
    // Told again as the graph came back, or as the recording began: it is new to those who never saw it begin.
    if (happening.Already && (!isHold || CameBackAt == happening.Tick))
        return part.Times == 0;
    // A hold is asked for once, however long it waits and however it ends.
    if (happening.Already && Has(part.NotHeld, happening.Each))
        return false;
    return isHold ? !Has(part.WaitingToHold, happening.Each) && !Has(part.Held, happening.Each)
                  : Begins(happening.Did);
}

void LogicPlayback::Take(const Happening& happening)
{
    LatestTick = happening.Tick;
    MoveState(happening);
    if (happening.Part == kNoPart)
        return;
    LogicPartPlayed& part = Played[happening.Part];
    const bool begins = BeginsAnew(happening);
    // One told again is no further failure.
    const bool isToldAgain = happening.Already && Has(part.NotHeld, happening.Each);
    MoveStanding(part, happening.Did, happening.Each);
    part.LastTick = happening.Tick;
    part.Times += begins ? 1 : 0;
    if (happening.Failed && !isToldAgain)
    {
        ++part.Failures;
        part.FailedTick = happening.Tick;
        part.FailedEarlier = happening.Already;
    }
    part.FailedLast = happening.Failed || (part.FailedLast && !begins);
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
