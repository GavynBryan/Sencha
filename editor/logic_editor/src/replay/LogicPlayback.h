#pragma once

#include <logic/graph/LogicGraphHistory.h>
#include <recording/PlayRecordingReader.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// What one part of a graph had done by a moment.
struct LogicPartPlayed
{
    // As the map calls it (LogicMapKeys.h).
    std::string Key;
    // A state entered, a step or a hold begun, an exit or a wire taken.
    std::uint32_t Times = 0;
    std::uint32_t Failures = 0;
    bool FailedLast = false;
    std::uint64_t LastTick = 0;
    // Which of each list around it wait or are held now, outermost first; one of none for a part in no list.
    std::vector<std::vector<std::uint16_t>> Waiting = {};
    std::vector<std::vector<std::uint16_t>> Held = {};
};

// One graph's lane of a recording, played to a moment.
class LogicPlayback
{
public:
    enum class Status : std::uint8_t
    {
        NotStarted,
        Running,
        Ended,
        Stopped,
    };

    // Takes what `lane` has done since this was last called.
    void Read(const PlayRecordingReader& recording, std::uint32_t lane);
    void Clear() { *this = {}; }
    // To the end of `tick`. Answers whether anything is different.
    bool GoTo(std::uint64_t tick);

    [[nodiscard]] Status Now() const { return Is; }
    // The key of the state it is in; empty for none.
    [[nodiscard]] std::string_view State() const;
    [[nodiscard]] std::uint64_t InStateSince() const { return StateSince; }
    // The last tick, up to the moment, at which anything happened; what did so then has just happened.
    [[nodiscard]] std::uint64_t Latest() const { return LatestTick; }
    // Null for one that does nothing in the whole of the recording.
    [[nodiscard]] const LogicPartPlayed* Find(std::string_view key) const;
    // Those of the whole recording, whether or not they had done anything yet.
    [[nodiscard]] const std::vector<LogicPartPlayed>& Parts() const { return Played; }

    // Places in the recording's records of all that the lane did, in order.
    struct Happening
    {
        std::uint64_t Tick = 0;
        std::size_t Record = 0;
        LogicGraphDid Did = LogicGraphDid::Started;
        // Places in Parts(); kNoPart for the graph as a whole, and for a record about no wire.
        std::size_t Part = kNoPart;
        std::size_t Wire = kNoPart;
        // It stood so before the history began.
        bool Already = false;
        bool Failed = false;
        std::vector<std::uint16_t> Each = {};
    };
    static constexpr std::size_t kNoPart = static_cast<std::size_t>(-1);
    [[nodiscard]] const std::vector<Happening>& Happenings() const { return All; }
    // How many of them were by the moment.
    [[nodiscard]] std::size_t Reached() const { return Next; }

private:
    [[nodiscard]] std::size_t PartOf(std::string_view key);
    void Rewind();
    void Take(const Happening& happening);
    void ForgetStanding();

    std::vector<Happening> All;
    std::vector<LogicPartPlayed> Played;
    std::map<std::string, std::size_t, std::less<>> Places;
    // Of the recording's records, those looked at.
    std::size_t Looked = 0;
    std::size_t Next = 0;
    Status Is = Status::NotStarted;
    std::size_t InState = kNoPart;
    std::uint64_t StateSince = 0;
    std::uint64_t LatestTick = 0;
};
