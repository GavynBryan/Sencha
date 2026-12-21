#include "PeakLimiter.h"

#include <math/Smoothing.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numeric>

namespace
{
    constexpr double kRecoverySeconds = 0.08;
    // Recovery slows as it nears full level and would never arrive; from here it is done.
    constexpr float kRecovered = 0.9995f;

    // The average gain can round a hair high.
    float UnderCeiling(float sample)
    {
        return std::clamp(sample, -PeakLimiter::kCeiling, PeakLimiter::kCeiling);
    }
}

PeakLimiter::PeakLimiter(float sampleRate)
    : RecoveryPerFrame(static_cast<float>(ExponentialApproachFactor(1.0 / static_cast<double>(sampleRate), kRecoverySeconds)))
{
    SafeGains.fill(1.0f);
    LowestRecentGains.fill(1.0f);
}

// The gain to apply now that `incoming` has joined the queue. Every average below that
// a peak's frame can meet is made only of gains already low enough for that peak, so
// the mix slides down before it and is never too loud at it (docs/audio/mixer.md).
float PeakLimiter::GainAfter(const StereoSample& incoming)
{
    const float peak = std::max(std::abs(incoming.Left), std::abs(incoming.Right));
    SafeGain += (1.0f - SafeGain) * RecoveryPerFrame;
    if (SafeGain > kRecovered)
        SafeGain = 1.0f;
    if (peak > kCeiling)
        SafeGain = std::min(SafeGain, kCeiling / peak);
    SafeGains[WriteAt] = SafeGain;
    LowestRecentGains[WriteAt] = *std::ranges::min_element(SafeGains);
    return std::accumulate(LowestRecentGains.begin(), LowestRecentGains.end(), 0.0f) / static_cast<float>(kWindowFrames);
}

void PeakLimiter::Process(std::span<float> stereo)
{
    assert(stereo.size() % 2 == 0);
    for (std::size_t at = 0; at + 1 < stereo.size(); at += 2)
    {
        const StereoSample incoming{ stereo[at], stereo[at + 1] };
        const float gain = GainAfter(incoming);
        Waiting[WriteAt] = incoming;
        WriteAt = (WriteAt + 1) % kWindowFrames;
        const StereoSample& oldest = Waiting[WriteAt];
        stereo[at] = UnderCeiling(oldest.Left * gain);
        stereo[at + 1] = UnderCeiling(oldest.Right * gain);
    }
}
