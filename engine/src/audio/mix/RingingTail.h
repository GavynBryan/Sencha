#pragma once

#include "LinearRamp.h"
#include "SampleDelay.h"
#include "StereoSample.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

struct RingingSettings
{
    float Seconds = 0.0f;   // for low sounds to fall by 60 dB
    float HighShare = 1.0f; // the share of Seconds that sounds at kHighsHz ring for
    float Level = 0.0f;     // how loud all of the ringing is together, against what made it
};

// The ringing of a room: what goes in comes out as a wash that dies away. Sound goes round a set of
// delays that feed each other, each pass a little quieter and duller. Allocates only when constructed.
// Docs: docs/audio/mixer.md, "Ringing".
class RingingTail
{
public:
    explicit RingingTail(float sampleRate);

    // Changes how what is already ringing dies away, and how loud what comes in from now on rings.
    void Set(const RingingSettings& settings, std::uint32_t glideFrames);
    [[nodiscard]] StereoSample Process(float sample);
    // Nothing is left that anyone could hear, and Process costs next to nothing.
    [[nodiscard]] bool IsQuiet() const { return QuietFrames >= LongestMemory; }

private:
    static constexpr std::size_t kLines = 8;
    using Pass = std::array<float, kLines>;

    struct Line
    {
        SampleDelay Delay;
        LinearRamp Kept;     // of the level, by each pass
        LinearRamp Dulling;
        float Dulled = 0.0f; // the last sample as it went back in
    };

    [[nodiscard]] float Smear(float sample);
    void SendRoundAgain(const Pass& heard, float entering);

    float SampleRate;
    std::vector<SampleDelay> Smears;
    std::vector<Line> Lines;
    LinearRamp EnteringLevel;
    std::size_t LongestMemory = 0;
    std::size_t QuietFrames = 0;
};
