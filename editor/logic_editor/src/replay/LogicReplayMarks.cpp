#include "replay/LogicReplayMarks.h"

#include "map/LogicMapKeys.h"

#include <format>
#include <string_view>

namespace
{
const MapNote kNotYet{ "Not yet", MapTone::Quiet };

std::string TimesText(std::uint32_t times)
{
    return times == 1 ? std::string("once") : std::format("{} times", times);
}

// " for 1, 3" of a list, " for 2 of 1" of a list within another; nothing for what is in no list.
std::string InstancesText(const std::vector<std::vector<std::uint16_t>>& standing)
{
    std::string text;
    for (const std::vector<std::uint16_t>& each : standing)
    {
        std::string one;
        for (const std::uint16_t place : each)
            one = one.empty() ? std::format("{}", place + 1) : std::format("{} of {}", place + 1, one);
        if (!one.empty())
            text += std::format("{}{}", text.empty() ? " for " : ", ", one);
    }
    return text;
}

MapNote DescribeStanding(const LogicPlayback& played, const LogicPartPlayed& part,
                         const std::function<std::string(std::uint64_t)>& timeOf)
{
    if (const LogicPlayback::Stay* const stay = played.InState(); stay != nullptr && played.State() == part.Key)
        return { std::format("Here since {}{}", stay->Earlier ? "before " : "", timeOf(stay->Since)),
                 MapTone::Live };
    if (!part.Waiting.empty())
        return { std::format("Waiting{}", InstancesText(part.Waiting)), MapTone::Live };
    if (!part.WaitingToHold.empty())
        return { std::format("Waiting to hold{}", InstancesText(part.WaitingToHold)), MapTone::Live };
    if (!part.Held.empty())
        return { std::format("Held{}", InstancesText(part.Held)), MapTone::Live };
    if (part.FailedLast)
        return { std::format("Failed {} {}, {} in all", part.FailedEarlier ? "before" : "at", timeOf(part.FailedTick),
                             TimesText(part.Failures)),
                 MapTone::Failed };
    if (part.Times == 0)
        return part.BeganUnseen ? MapNote{ "Not known yet", MapTone::Quiet } : kNotYet;
    const MapTone tone = part.LastTick == played.Latest() ? MapTone::Live : MapTone::Plain;
    const std::string failed = part.Failures > 0 ? std::format(", failed {}", TimesText(part.Failures)) : std::string();
    return { std::format("Done {}{}", TimesText(part.Times), failed), tone };
}
} // namespace

MapNote DescribePlayedPart(const LogicPlayback& played, std::string_view key,
                           const std::function<std::string(std::uint64_t)>& timeOf)
{
    const LogicPartPlayed* part = played.Find(key);
    const bool isEnd = key == kLogicMapEnd;
    if (isEnd && played.HasEnded())
        return { "Ended", MapTone::Live };
    return isEnd || part == nullptr ? kNotYet : DescribeStanding(played, *part, timeOf);
}

void MarkPlayedOnMap(BoxMap& map, const LogicPlayback& played, const std::function<std::string(std::uint64_t)>& timeOf)
{
    for (MapBox& box : map.Boxes)
    {
        MapNote note = DescribePlayedPart(played, box.Key, timeOf);
        box.Tone = note.Tone;
        box.Notes.push_back(std::move(note));
    }
    for (MapArrow& arrow : map.Arrows)
    {
        const LogicPartPlayed* part = played.Find(arrow.Key);
        const bool isTaken = part != nullptr && part->Times > 0;
        arrow.Tone = !isTaken                               ? MapTone::Quiet
            : part->LastTick == played.Latest()             ? MapTone::Live
                                                            : MapTone::Plain;
        if (isTaken)
            arrow.Label += std::format("{}\xC3\x97{}", arrow.Label.empty() ? "" : " ", part->Times);
    }
}
