#pragma once

#include "preview/TickPacer.h"
#include "recording/PlayRecordingFeed.h"
#include "replay/LogicPlayback.h"

#include <recording/PlayRecordingReader.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

// A recording of play watched in Kairo, GUI-free (docs/editor/kairo-workspace.md): the moment it is at, and which of
// its lanes the graph on show is played from.
class LogicReplay
{
public:
    // At its end, going on with the game while that still writes it. One that does not open leaves this as it was.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    // The same of one that is no file.
    void Watch(std::shared_ptr<PlayRecordingFeed> feed);
    void Close();
    [[nodiscard]] bool IsWatching(const PlayRecordingFeed& feed) const { return Feed.get() == &feed; }
    [[nodiscard]] bool IsOpen() const { return Feed != nullptr; }
    // Empty for one that is no file.
    [[nodiscard]] const std::filesystem::path& File() const { return Path; }
    [[nodiscard]] const PlayRecordingReader& Recording() const { return Feed != nullptr ? Feed->Recording() : None; }

    // Another number for each recording, for whoever keeps what it made of one.
    [[nodiscard]] std::uint64_t Opening() const { return Openings; }

    // Reads what was added to it, and plays on.
    void Advance(double wallSeconds);

    // Whether anything was added to it within the last half second.
    [[nodiscard]] bool IsGrowing() const { return SinceAdded < 0.5; }

    // The graph on show, by its asset. Of several lanes that ran it, one that the lane before it ran comes first.
    void ShowGraph(std::string_view asset);
    void ChooseLane(std::uint32_t lane);
    // None while the recording has no lane of the graph on show.
    [[nodiscard]] std::optional<std::uint32_t> Lane() const { return Played; }
    [[nodiscard]] const LogicPlayback& Playback() const { return OfLane; }
    // Moves on whenever what the playback says does.
    [[nodiscard]] std::uint64_t Revision() const { return Changes; }

    // The tick shown, to its end.
    [[nodiscard]] std::uint64_t Moment() const { return At; }
    [[nodiscard]] double SecondsOf(std::uint64_t tick) const;
    [[nodiscard]] std::uint64_t TickAt(double seconds) const;
    void GoTo(std::uint64_t tick);
    // To the next moment at which this graph did anything, or the one before. At the end, one that goes on when it is
    // asked to is asked.
    void StepForward();
    void StepBack();

    // Whether it stays at the end of what is recorded.
    [[nodiscard]] bool IsLive() const { return Live; }
    void GoLive();
    [[nodiscard]] bool IsPlaying() const { return Pace.IsPlaying(); }
    // At the end, on from there where it can be asked to go on, and from the start again otherwise.
    void Play();
    void Pause() { Pace.Pause(); }
    // Where it is and whether it goes on, for whoever may want to be back there.
    struct Whereabouts
    {
        std::uint64_t Moment = 0;
        bool Live = true;
        bool Playing = false;
    };
    [[nodiscard]] Whereabouts Where() const { return { .Moment = At, .Live = Live, .Playing = IsPlaying() }; }
    void GoBackTo(const Whereabouts& where);
    [[nodiscard]] double Speed() const { return Pace.Speed(); }
    [[nodiscard]] bool SetSpeed(double speed) { return Pace.SetSpeed(speed); }

private:
    void Show(std::uint64_t tick);
    [[nodiscard]] double TicksPerSecond() const;
    void TakeLane(std::optional<std::uint32_t> lane);
    // At the end of what is recorded, to the lane of what the one shown was of when that has come back anew.
    void FollowIntoNewLanes();

    std::shared_ptr<PlayRecordingFeed> Feed;
    std::filesystem::path Path;
    PlayRecordingReader None;
    std::optional<std::uint32_t> Played;
    LogicPlayback OfLane;
    // Lanes looked at for one to follow into.
    std::size_t LanesSeen = 0;
    double SinceAdded = 0.0;
    std::uint64_t Changes = 1;
    std::uint64_t At = 0;
    std::uint64_t Openings = 0;
    TickPacer Pace;
    bool Live = true;
};
