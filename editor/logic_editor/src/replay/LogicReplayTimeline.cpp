#include "replay/LogicReplayTimeline.h"

#include "replay/LogicReplay.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace
{
// As finely as a deck as wide as a large screen can tell apart.
constexpr double kMostApart = 400.0;

std::string_view NameInKey(std::string_view key)
{
    const std::size_t open = key.rfind('{');
    return open != std::string_view::npos ? key.substr(open + 1, key.rfind('}') - open - 1) : key;
}

class LaneMaker
{
public:
    LaneMaker(const LogicReplay& replay, WorkspaceTimelineFacet& facet)
        : Replay(replay)
        , Facet(facet)
        , Least(std::max((facet.End - facet.Start) / kMostApart, 0.0))
    {
    }

    void Make()
    {
        for (const LogicPlayback::Happening& happening : Replay.Playback().Happenings())
        {
            const LogicGraphDid did = happening.Did;
            if (did == LogicGraphDid::EnteredState)
                Enter(happening);
            else if (did == LogicGraphDid::LeftState || did == LogicGraphDid::Ended || did == LogicGraphDid::Stopped)
                Leave(happening.Tick);
            if (happening.Failed)
                MarkFailure(happening);
        }
        if (Entered)
            Leave(Replay.Recording().LastTick() + 1);
    }

private:
    void Enter(const LogicPlayback::Happening& happening)
    {
        Leave(happening.Tick);
        Entered = happening.Tick;
        State = NameInKey(Replay.Playback().Parts()[happening.Part].Key);
    }

    void Leave(std::uint64_t tick)
    {
        if (!Entered)
            return;
        const double start = Replay.SecondsOf(*std::exchange(Entered, std::nullopt));
        const double end = Replay.SecondsOf(tick);
        std::vector<TimelineSpan>& spans = Facet.Lanes.front().Spans;
        const bool isShort = end - start < Least;
        if (isShort && Together > 0 && end - spans.back().Start < 2.0 * Least)
        {
            spans.back().End = end;
            spans.back().Label = std::format("{} states", ++Together);
            return;
        }
        spans.push_back({ .Key = std::format("state:{}", Replay.TickAt(start)), .Start = start, .End = end,
                          .Label = std::string(State) });
        Together = isShort ? 1 : 0;
    }

    void MarkFailure(const LogicPlayback::Happening& happening)
    {
        const double time = Replay.SecondsOf(happening.Tick);
        if (!Facet.Marks.empty() && time - Facet.Marks.back().Time < Least)
        {
            Facet.Marks.back().Label = std::format("{} failures", ++Failures);
            return;
        }
        Failures = 1;
        Facet.Marks.push_back({ .Key = std::format("failed:{}", happening.Tick), .Time = time,
                                .Label = DescribePlayRecord(Replay.Recording().Records()[happening.Record]),
                                .Shape = TimelineMarkShape::Diamond });
    }

    const LogicReplay& Replay;
    WorkspaceTimelineFacet& Facet;
    // Of the clock, that can be told apart.
    double Least;
    std::optional<std::uint64_t> Entered;
    std::string_view State;
    // How many states the last span stands for, when it is of short ones.
    std::size_t Together = 0;
    std::size_t Failures = 0;
};
} // namespace

WorkspaceTimelineFacet LogicReplayTimeline::Of(const LogicReplay& replay)
{
    if (!replay.IsOpen())
    {
        *this = {};
        return {};
    }
    const PlayRecordingReader& recording = replay.Recording();
    if (File != replay.Source().File() || Lane != replay.Lane() || Through != recording.LastTick())
    {
        File = replay.Source().File();
        Lane = replay.Lane();
        Through = recording.LastTick();
        Made = { .Clock = "Recording", .Start = replay.SecondsOf(recording.FirstTick()),
                 .End = replay.SecondsOf(Through + 1) };
        if (Lane)
        {
            Made.Lanes.push_back({ .Label = "States" });
            LaneMaker(replay, Made).Make();
        }
    }
    Made.Time = replay.SecondsOf(replay.Moment());
    Made.Playing = replay.IsPlaying();
    Made.Live = replay.IsLive();
    Made.Readout = std::format("{:.2f} s, tick {}", Made.Time, replay.Moment());
    return Made;
}

std::optional<std::uint64_t> LogicReplayTimeline::TickOf(std::string_view key)
{
    const std::size_t colon = key.find(':');
    std::uint64_t tick = 0;
    if (colon == std::string_view::npos
        || std::from_chars(key.data() + colon + 1, key.data() + key.size(), tick).ec != std::errc{})
        return std::nullopt;
    return tick;
}
