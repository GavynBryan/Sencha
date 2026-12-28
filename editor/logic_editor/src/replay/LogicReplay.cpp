#include "replay/LogicReplay.h"

#include "recording/PlayRecordingFile.h"

#include <logic/graph/LogicGraphRecording.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
// How many ticks one frame asks for: past a stall they are dropped rather than caught up.
constexpr std::uint64_t kMostTicksAskedFor = 8;
} // namespace

bool LogicReplay::Open(const std::filesystem::path& file, std::string& error)
{
    auto opened = std::make_shared<PlayRecordingFile>();
    if (!opened->Open(file, error))
        return false;
    Watch(std::move(opened));
    Path = file;
    return true;
}

void LogicReplay::Watch(std::shared_ptr<PlayRecordingFeed> feed)
{
    Close();
    Feed = std::move(feed);
    GoLive();
}

void LogicReplay::Close()
{
    // Neither ever tells of two recordings.
    const std::uint64_t changes = Changes + 1;
    const std::uint64_t openings = Openings + 1;
    *this = {};
    Changes = changes;
    Openings = openings;
}

double LogicReplay::SecondsOf(std::uint64_t tick) const
{
    return static_cast<double>(tick) * Recording().TickSeconds();
}

std::uint64_t LogicReplay::TickAt(double seconds) const
{
    const double tick = Recording().TickSeconds() > 0.0 ? std::round(seconds / Recording().TickSeconds()) : 0.0;
    return static_cast<std::uint64_t>(std::clamp(tick, static_cast<double>(Recording().FirstTick()),
                                                 static_cast<double>(Recording().LastTick())));
}

void LogicReplay::Advance(double wallSeconds)
{
    if (!IsOpen())
        return;
    if (Live && IsPlaying())
        Feed->GoOn(Pace.Due(wallSeconds, TicksPerSecond(), kMostTicksAskedFor));
    const PlayRecordingFeed::Added added = Feed->ReadOn();
    SinceAdded = added == PlayRecordingFeed::Added::Nothing ? SinceAdded + wallSeconds : 0.0;
    if (added == PlayRecordingFeed::Added::Another)
    {
        ++Openings;
        LanesSeen = 0;
        TakeLane(std::nullopt);
        GoLive();
    }
    FollowIntoNewLanes();
    if (Played)
        OfLane.Read(Recording(), *Played);
    Show(Live ? Recording().LastTick() : At);
    if (Live && !Feed->CanGoOn())
        Pace.Pause();
    if (Live || !IsPlaying())
        return;
    const std::uint64_t left = Recording().LastTick() - At;
    Show(At + Pace.Due(wallSeconds, TicksPerSecond(), left));
    if (At >= Recording().LastTick())
        GoLive();
}

void LogicReplay::ShowGraph(std::string_view asset)
{
    const std::vector<PlayLane>& lanes = Recording().Lanes();
    if (Played && lanes[*Played].Asset == asset)
        return;
    std::optional<std::uint32_t> best;
    bool isNear = false;
    for (std::uint32_t lane = 0; lane < lanes.size() && !isNear; ++lane)
    {
        if (asset.empty() || lanes[lane].Kind != kLogicGraphLane || lanes[lane].Asset != asset)
            continue;
        isNear = Played && (lanes[lane].Within == Played || lanes[*Played].Within == lane);
        if (!best || isNear)
            best = lane;
    }
    if (best == Played)
        return;
    TakeLane(best);
    if (best && !isNear)
        LanesSeen = *best;
}

void LogicReplay::FollowIntoNewLanes()
{
    // A level loaded again gives an entity the name it had and another number, and so its graph another lane.
    const std::vector<PlayLane>& lanes = Recording().Lanes();
    std::optional<std::uint32_t> anew;
    for (; Live && LanesSeen < lanes.size(); ++LanesSeen)
        if (const PlayLane& lane = lanes[LanesSeen]; Played && LanesSeen > *Played
            && lane.Kind == lanes[*Played].Kind && lane.Entity == lanes[*Played].Entity
            && lane.Asset == lanes[*Played].Asset && lane.Label == lanes[*Played].Label)
            anew = static_cast<std::uint32_t>(LanesSeen);
    if (anew)
        TakeLane(anew);
}

void LogicReplay::ChooseLane(std::uint32_t lane)
{
    if (lane >= Recording().Lanes().size())
        return;
    // It stays with this one until another comes.
    LanesSeen = Recording().Lanes().size();
    if (Played != lane)
        TakeLane(lane);
}

void LogicReplay::TakeLane(std::optional<std::uint32_t> lane)
{
    Played = lane;
    OfLane.Clear();
    if (Played)
        OfLane.Read(Recording(), *Played);
    (void)OfLane.GoTo(At);
    ++Changes;
}

void LogicReplay::Show(std::uint64_t tick)
{
    At = std::clamp(tick, Recording().FirstTick(), Recording().LastTick());
    if (OfLane.GoTo(At))
        ++Changes;
}

void LogicReplay::GoTo(std::uint64_t tick)
{
    Pace.Pause();
    Live = false;
    Show(tick);
}

double LogicReplay::TicksPerSecond() const
{
    return Recording().TickSeconds() > 0.0 ? 1.0 / Recording().TickSeconds() : 0.0;
}

void LogicReplay::StepForward()
{
    if (IsOpen() && Live && Feed->CanGoOn())
    {
        Pace.Pause();
        (void)Feed->GoOnToNext();
        return;
    }
    const std::vector<LogicPlayback::Happening>& all = OfLane.Happenings();
    GoTo(OfLane.HappenedByNow() < all.size() ? all[OfLane.HappenedByNow()].Tick : Recording().LastTick());
}

void LogicReplay::StepBack()
{
    // Past what has just happened, unless the moment is later than that.
    const std::vector<LogicPlayback::Happening>& all = OfLane.Happenings();
    std::size_t before = OfLane.HappenedByNow();
    while (before > 0 && all[before - 1].Tick >= At)
        --before;
    GoTo(before > 0 ? all[before - 1].Tick : Recording().FirstTick());
}

void LogicReplay::GoLive()
{
    Pace.Pause();
    Live = true;
    Show(Recording().LastTick());
}

void LogicReplay::GoBackTo(const Whereabouts& where)
{
    if (where.Live)
        return GoLive();
    GoTo(where.Moment);
    if (where.Playing)
        Play();
}

void LogicReplay::Play()
{
    if (IsOpen() && Live && Feed->CanGoOn())
        return Pace.Play();
    if (At >= Recording().LastTick())
        Show(Recording().FirstTick());
    Live = false;
    Pace.Play();
}
