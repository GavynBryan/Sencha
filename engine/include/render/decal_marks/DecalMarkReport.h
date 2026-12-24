#pragma once

#include <core/logging/RepeatedFailureLog.h>

#include <array>

class Logger;
struct DecalMarkStats;

// Says which limits of the marks a run of frames reached.
class DecalMarkReport
{
public:
    // Once for each DecalMarks::Update. Without a logger it only counts.
    void Note(const DecalMarkStats& update, Logger* log);

private:
    // In a long fight marks make room for one another every few frames, and that is one episode.
    static constexpr std::uint32_t kQuietFrames = 600;
    std::array<RepeatedFailureLog, 4> Episodes{ RepeatedFailureLog(kQuietFrames), RepeatedFailureLog(kQuietFrames),
                                                RepeatedFailureLog(kQuietFrames), RepeatedFailureLog(kQuietFrames) };
};
