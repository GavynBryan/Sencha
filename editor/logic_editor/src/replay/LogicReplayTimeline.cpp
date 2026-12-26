#include "replay/LogicReplayTimeline.h"

#include "replay/LogicReplay.h"
#include "text/NumberAfter.h"

#include <algorithm>
#include <format>
#include <utility>

namespace
{
// As finely as a deck as wide as a large screen can tell apart.
constexpr std::uint64_t kMostApart = 400;
constexpr std::string_view kState = "state:";
constexpr std::string_view kFailed = "failed:";

std::string_view NameInKey(std::string_view key)
{
    const std::size_t open = key.rfind('{');
    const std::size_t close = key.rfind('}');
    const bool isNamed = open != std::string_view::npos && close != std::string_view::npos && open < close;
    return isNamed ? key.substr(open + 1, close - open - 1) : key;
}

class LaneMaker
{
public:
    LaneMaker(const LogicReplay& replay, WorkspaceTimelineFacet& facet)
        : Replay(replay)
        , Facet(facet)
        , Least((facet.End - facet.Start) / static_cast<double>(kMostApart))
    {
    }

    void Make()
    {
        for (const LogicPlayback::Happening& happening : Replay.Playback().Happenings())
        {
            const LogicGraphDid did = happening.Did;
            if (did == LogicGraphDid::EnteredState && happening.Part != LogicPlayback::kNoPart)
                Enter(happening);
            else if (did == LogicGraphDid::LeftState || did == LogicGraphDid::Ended || did == LogicGraphDid::Stopped)
                Leave(happening.Tick);
            // One that stood so already failed some time before.
            if (happening.Failed && !happening.Already)
                MarkFailure(happening);
        }
        if (Entered)
            Leave(Replay.Recording().LastTick() + 1);
    }

private:
    void Enter(const LogicPlayback::Happening& happening)
    {
        // It was in it all along, through an edit or a save.
        if (happening.Already && Entered && State == happening.Part)
            return;
        Leave(happening.Tick);
        Entered = happening.Tick;
        State = happening.Part;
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
        spans.push_back({ .Key = std::format("{}{}", kState, Replay.TickAt(start)), .Start = start, .End = end,
                          .Label = std::string(NameInKey(Replay.Playback().Parts()[State].Key)) });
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
        Facet.Marks.push_back({ .Key = std::format("{}{}", kFailed, happening.Tick), .Time = time,
                                .Label = DescribePlayRecord(Replay.Recording().Records()[happening.Record]),
                                .Shape = TimelineMarkShape::Diamond });
    }

    const LogicReplay& Replay;
    WorkspaceTimelineFacet& Facet;
    // Of the clock, that can be told apart.
    double Least;
    std::optional<std::uint64_t> Entered;
    std::size_t State = LogicPlayback::kNoPart;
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
    if (Opening != replay.Opening() || Lane != replay.Lane() || IsDue(replay))
    {
        Opening = replay.Opening();
        Lane = replay.Lane();
        Through = recording.LastTick();
        OfHappenings = replay.Playback().Happenings().size();
        Made = { .Clock = "Recording", .Start = replay.SecondsOf(recording.FirstTick()),
                 .End = replay.SecondsOf(Through + 1) };
        if (Lane)
        {
            Made.Lanes.push_back({ .Label = "States" });
            LaneMaker(replay, Made).Make();
        }
    }
    Seen = recording.LastTick();
    Made.End = replay.SecondsOf(Seen + 1);
    Made.Time = replay.SecondsOf(replay.Moment());
    Made.Playing = replay.IsPlaying();
    Made.Live = replay.IsLive();
    Made.Readout = std::format("{:.2f} s, tick {}", Made.Time, replay.Moment());
    return Made;
}

// While a game writes on, only once what is new could be told apart; when it pauses, at once.
bool LogicReplayTimeline::IsDue(const LogicReplay& replay) const
{
    const std::uint64_t last = replay.Recording().LastTick();
    const bool isNew = last != Through || replay.Playback().Happenings().size() != OfHappenings;
    return isNew && (last == Seen || last > Through + (last - replay.Recording().FirstTick()) / kMostApart);
}

std::optional<std::uint64_t> LogicReplayTimeline::TickOf(std::string_view key)
{
    const std::optional<std::uint64_t> state = NumberAfter(key, kState);
    return state ? state : NumberAfter(key, kFailed);
}
