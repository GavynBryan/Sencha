#pragma once

#include <recording/PlayRecording.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Makes the lines of one recording from what sources tell it. Whoever records takes them and puts them somewhere.
class PlayRecordingWriter
{
public:
    explicit PlayRecordingWriter(double tickSeconds);

    // The lane that goes by `key` in this recording. `describe` answers a PlayLane, and is asked once.
    template<typename Describe>
    [[nodiscard]] std::uint32_t Lane(const std::string& key, Describe&& describe)
    {
        if (const auto known = Lanes.find(key); known != Lanes.end())
            return known->second;
        // Before its own number is given: describing it may open the lane it is within.
        const PlayLane lane = describe();
        return Open(key, lane);
    }
    // Of an earlier tick than the last of its lane, it is written as of that one: a client's clock is a guess at the
    // server's, and may be put back.
    void Add(const PlayRecord& record);
    // `count` things of this kind happened that no history kept long enough.
    void AddLost(std::string_view kind, std::uint64_t count);
    // Time has come this far, whether or not anything happened.
    void Reach(std::uint64_t tick);

    // The recording ends here though play goes on, and why.
    void CutShort(std::string_view why);

    // How far into the history of this name the recording is, for its source to keep. Zero at first.
    [[nodiscard]] std::uint64_t& SeenOf(const std::string& history) { return Seen[history]; }

    // The lines made since they were last taken, each whole.
    [[nodiscard]] std::string Take() { return std::exchange(Lines, {}); }

private:
    std::uint32_t Open(const std::string& key, const PlayLane& lane);
    void Append(JsonValue::Object line);

    std::string Lines;
    std::map<std::string, std::uint32_t> Lanes;
    // Of each lane, the tick of its last record.
    std::vector<std::uint64_t> LaneTicks;
    std::map<std::string, std::uint64_t> Seen;
    std::uint64_t Reached = 0;
};
