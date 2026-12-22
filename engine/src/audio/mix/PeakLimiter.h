#pragma once

#include "StereoSample.h"

#include <array>
#include <cstddef>
#include <span>

// Holds a stereo mix at or under a ceiling by turning it down just before a peak
// arrives, then letting it back up over a moment. To see a peak coming, what comes
// out is kDelayFrames behind what went in.
class PeakLimiter
{
public:
    static constexpr std::size_t kWindowFrames = 64;
    // A frame goes in before the oldest comes out, so it waits one less than the window.
    static constexpr std::size_t kDelayFrames = kWindowFrames - 1;
    static constexpr float kCeiling = 0.98f;

    explicit PeakLimiter(float sampleRate);

    // Interleaved left and right, in place.
    void Process(std::span<float> stereo);

private:
    [[nodiscard]] float GainAfter(const StereoSample& incoming);

    // The last window of frames, and two gains for each, all written at WriteAt.
    std::array<StereoSample, kWindowFrames> Waiting{};
    std::array<float, kWindowFrames> SafeGains{};
    std::array<float, kWindowFrames> LowestRecentGains{};
    std::size_t WriteAt = 0;
    float SafeGain = 1.0f;
    float RecoveryPerFrame;
};
