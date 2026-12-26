#pragma once

#include <logic/graph/LogicGraphHistory.h>
#include <recording/PlayRecordingReader.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What one part of a graph had done by a moment.
struct LogicPartPlayed
{
    // As the map calls it (LogicMapKeys.h).
    std::string Key;
    // What the recording first says of it is that it stood so already; until then nobody knows.
    bool BeganUnseen = false;
    // A state entered, a step begun, a hold asked for, an exit or a wire taken.
    std::uint32_t Times = 0;
    std::uint32_t Failures = 0;
    // Whether it failed the last time, and when. FailedEarlier: by then, but the recording does not hold when.
    bool FailedLast = false;
    std::uint64_t FailedTick = 0;
    bool FailedEarlier = false;
    std::uint64_t LastTick = 0;
    // Which of each list around it wait, wait to be held, are held or could not be, outermost first; one of none for
    // a part in no list.
    std::vector<std::vector<std::uint16_t>> Waiting = {};
    std::vector<std::vector<std::uint16_t>> WaitingToHold = {};
    std::vector<std::vector<std::uint16_t>> Held = {};
    std::vector<std::vector<std::uint16_t>> NotHeld = {};
};

// One graph's lane of a recording, played to a moment.
class LogicPlayback
{
public:
    static constexpr std::size_t kNoPart = static_cast<std::size_t>(-1);

    // Takes what `lane` has done since this was last called.
    void Read(const PlayRecordingReader& recording, std::uint32_t lane);
    void Clear() { *this = {}; }
    // To the end of `tick`. Answers whether anything is different.
    bool GoTo(std::uint64_t tick);

    // By a step or an exit of its own.
    [[nodiscard]] bool HasEnded() const { return Ended; }
    // The time it was in one state, from when it entered it until it left.
    struct Stay
    {
        std::size_t Part = 0;
        std::uint64_t Since = 0;
        // Without it, it is there still.
        std::optional<std::uint64_t> Until = {};
        // It was in it already then, for longer than the recording knows.
        bool Earlier = false;
        // Places in Happenings() of what began and ended it.
        std::size_t Begun = 0;
        std::size_t Over = kNoPart;
    };
    // All of the recording's, in order.
    [[nodiscard]] const std::vector<Stay>& Stays() const { return States; }
    // The one it is in; null for none.
    [[nodiscard]] const Stay* InState() const;
    // Its key; empty for none.
    [[nodiscard]] std::string_view State() const;
    // The last tick, up to the moment, at which anything happened; what did so then has just happened.
    [[nodiscard]] std::uint64_t Latest() const { return LatestTick; }
    // Null for one that does nothing in the whole of the recording.
    [[nodiscard]] const LogicPartPlayed* Find(std::string_view key) const;
    // Those of the whole recording, whether or not they had done anything yet.
    [[nodiscard]] const std::vector<LogicPartPlayed>& Parts() const { return Played; }

    struct Happening
    {
        std::uint64_t Tick = 0;
        // Its place in the recording's records.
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
    // All that the lane did, in order.
    [[nodiscard]] const std::vector<Happening>& Happenings() const { return All; }
    // Places in it of those about a part or a wire, in order.
    [[nodiscard]] const std::vector<std::size_t>& HappenedTo(std::size_t part) const { return About[part]; }
    // How many of them were by the moment.
    [[nodiscard]] std::size_t HappenedByNow() const { return Next; }

private:
    [[nodiscard]] std::size_t PartOf(std::string_view key);
    void Rewind();
    void Take(const Happening& happening);
    void NoteStay(const Happening& happening);
    void NoteFlow(const Happening& happening);
    void ForgetStanding();
    [[nodiscard]] bool BeginsAnew(const Happening& happening) const;

    std::vector<Happening> All;
    std::vector<LogicPartPlayed> Played;
    std::vector<std::vector<std::size_t>> About;
    std::vector<Stay> States;
    std::map<std::string, std::size_t, std::less<>> Places;
    // Of the recording's records, those looked at.
    std::size_t Looked = 0;
    std::size_t Next = 0;
    bool Ended = false;
    std::optional<std::uint64_t> CameBackAt;
    std::uint64_t LatestTick = 0;
};
