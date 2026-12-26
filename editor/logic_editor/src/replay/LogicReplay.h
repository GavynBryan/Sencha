#pragma once

#include "recording/PlayRecordingFile.h"
#include "replay/LogicPlayback.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// A recording of play opened in Kairo, GUI-free (docs/editor/kairo-workspace.md): the moment it is at, and which of
// its lanes the graph on show is played from.
class LogicReplay
{
public:
    // At its end, going on with the game while that still writes it. One that does not open leaves this as it was.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    void Close();
    [[nodiscard]] bool IsOpen() const { return File.IsOpen(); }
    [[nodiscard]] const PlayRecordingFile& Source() const { return File; }
    [[nodiscard]] const PlayRecordingReader& Recording() const { return File.Recording(); }

    // Reads what was added to it, and plays on.
    void Advance(double wallSeconds);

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
    // To the next moment at which this graph did anything, or the one before.
    void StepForward();
    void StepBack();

    // Whether it stays at the end of what is recorded.
    [[nodiscard]] bool IsLive() const { return Live; }
    void GoLive();
    [[nodiscard]] bool IsPlaying() const { return Playing; }
    void Play();
    void Pause() { Playing = false; }
    [[nodiscard]] double Speed() const { return Rate; }
    void SetSpeed(double speed);

private:
    void Show(std::uint64_t tick);
    void TakeLane(std::optional<std::uint32_t> lane);

    PlayRecordingFile File;
    std::optional<std::uint32_t> Played;
    LogicPlayback OfLane;
    std::uint64_t Changes = 1;
    std::uint64_t At = 0;
    // Of a tick, played but not yet shown.
    double Pending = 0.0;
    double Rate = 1.0;
    bool Live = true;
    bool Playing = false;
};
