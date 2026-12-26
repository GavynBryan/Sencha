#include "replay/LogicReplay.h"

#include <logic/graph/LogicGraphRecording.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

bool LogicReplay::Open(const std::filesystem::path& file, std::string& error)
{
    PlayRecordingFile opened;
    if (!opened.Open(file, error))
        return false;
    Close();
    File = std::move(opened);
    GoLive();
    return true;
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
    if (File.ReadOn() == PlayRecordingFile::Added::Another)
    {
        ++Openings;
        TakeLane(std::nullopt);
        GoLive();
    }
    if (Played)
        OfLane.Read(Recording(), *Played);
    if (Live)
    {
        Show(Recording().LastTick());
        return;
    }
    if (!IsPlaying() || Recording().TickSeconds() <= 0.0)
        return;
    const std::uint64_t left = Recording().LastTick() - At;
    Show(At + Pace.Due(wallSeconds, 1.0 / Recording().TickSeconds(), left));
    if (At >= Recording().LastTick())
        GoLive();
}

void LogicReplay::ShowGraph(std::string_view asset)
{
    const std::vector<PlayLane>& lanes = Recording().Lanes();
    if (Played && lanes[*Played].Asset == asset)
        return;
    std::optional<std::uint32_t> best;
    for (std::uint32_t lane = 0; lane < lanes.size(); ++lane)
    {
        if (asset.empty() || lanes[lane].Kind != kLogicGraphLane || lanes[lane].Asset != asset)
            continue;
        const bool isNear = Played && (lanes[lane].Within == Played || lanes[*Played].Within == lane);
        if (!best || isNear)
            best = lane;
        if (isNear)
            break;
    }
    if (best != Played)
        TakeLane(best);
}

void LogicReplay::ChooseLane(std::uint32_t lane)
{
    if (lane < Recording().Lanes().size() && Played != lane)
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

void LogicReplay::StepForward()
{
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
    // From the start again where there is nothing further on.
    if (At >= Recording().LastTick())
        Show(Recording().FirstTick());
    Live = false;
    Pace.Play();
}
