#include "PeakLimiter.h"

#include <math/Smoothing.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace
{
    constexpr double kRecoverySeconds = 0.08;
}

PeakLimiter::PeakLimiter(float sampleRate)
    : RecoveryPerFrame(static_cast<float>(ExponentialApproachFactor(1.0 / static_cast<double>(sampleRate), kRecoverySeconds)))
{
    Needed.fill(1.0f);
    Held.fill(1.0f);
}

// Each frame needs some gain to stay under the ceiling. Holding the lowest need of
// the last window, then averaging a window of those, slides down to a peak's gain
// exactly as the peak leaves the delay, and never sits above it.
float PeakLimiter::GainFor(const Frame& incoming)
{
    const float peak = std::max(std::abs(incoming.Left), std::abs(incoming.Right));
    Recovering += (1.0f - Recovering) * RecoveryPerFrame;
    if (peak > kCeiling)
        Recovering = std::min(Recovering, kCeiling / peak);
    Needed[Cursor] = Recovering;
    Held[Cursor] = *std::ranges::min_element(Needed);
    return std::accumulate(Held.begin(), Held.end(), 0.0f) / static_cast<float>(kWindowFrames);
}

void PeakLimiter::Process(std::span<float> stereo)
{
    for (std::size_t at = 0; at + 1 < stereo.size(); at += 2)
    {
        const Frame incoming{ stereo[at], stereo[at + 1] };
        const float gain = GainFor(incoming);
        Delayed[Cursor] = incoming;
        Cursor = (Cursor + 1) % kWindowFrames;
        const Frame& leaving = Delayed[Cursor];
        stereo[at] = leaving.Left * gain;
        stereo[at + 1] = leaving.Right * gain;
    }
}
