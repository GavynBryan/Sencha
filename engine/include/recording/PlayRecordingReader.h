#pragma once

#include <recording/PlayRecording.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Lanes and records together: some four times what a recording of the usual size holds.
inline constexpr std::size_t kMostPlayRecordsRead = 2'000'000;
inline constexpr std::size_t kLongestPlayRecordingLine = 1024 * 1024;

// Reads a recording as it grows. What a later version adds to a line is kept or passed over, never refused.
class PlayRecordingReader
{
public:
    // One that holds more than `most` is read as if it were cut short there.
    PlayRecordingReader() = default;
    explicit PlayRecordingReader(std::size_t most)
        : Most(most)
    {
    }

    // Takes what was added to it. A line not yet whole waits for the rest.
    void Read(std::string_view added);

    // Whether its first line, which says what it is, was read.
    [[nodiscard]] bool HasBegun() const { return Begun; }
    // Why it is not a recording that can be read; empty while it is.
    [[nodiscard]] const std::string& Problem() const { return Refused; }
    [[nodiscard]] double TickSeconds() const { return SecondsPerTick; }
    [[nodiscard]] const std::vector<PlayLane>& Lanes() const { return LanesRead; }
    // As they were recorded; those of one lane are in the order they happened.
    [[nodiscard]] const std::vector<PlayRecord>& Records() const { return RecordsRead; }
    [[nodiscard]] std::uint64_t FirstTick() const { return First; }
    [[nodiscard]] std::uint64_t LastTick() const { return Last; }
    // Why it ends before play did; empty when nothing cut it short.
    [[nodiscard]] const std::string& CutShort() const { return CutShortBy; }
    // Records that no history kept long enough to be written, and lines that say nothing known.
    [[nodiscard]] std::uint64_t Lost() const { return LostRecords; }
    [[nodiscard]] std::size_t NotUnderstood() const { return OtherLines; }

private:
    void Take(std::string_view part);
    void EndLine();
    void ReadLine(std::string_view line);
    void ReadHeader(const JsonValue& line);
    [[nodiscard]] bool ReadLane(const JsonValue& line);
    [[nodiscard]] bool ReadRecord(const JsonValue& line);
    void Reach(std::uint64_t tick);

    std::size_t Most = kMostPlayRecordsRead;
    std::string Unfinished;
    bool IsTooLong = false;
    std::string Refused;
    std::string CutShortBy;
    bool Begun = false;
    bool HasTick = false;
    double SecondsPerTick = 0.0;
    std::vector<PlayLane> LanesRead;
    // Of each lane, the tick of its last record.
    std::vector<std::uint64_t> LaneTicks;
    std::vector<PlayRecord> RecordsRead;
    std::uint64_t First = 0;
    std::uint64_t Last = 0;
    std::uint64_t LostRecords = 0;
    std::size_t OtherLines = 0;
};

// What it says it did, or everything else it holds where it says nothing.
[[nodiscard]] std::string DescribePlayRecord(const PlayRecord& record);
