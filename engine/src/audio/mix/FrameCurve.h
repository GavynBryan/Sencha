#pragma once

#include "StereoSample.h"

#include <cstdint>

// Four frames next to each other in one channel, the middle two around the place being read.
struct NeighbourFrames
{
    float Before = 0.0f;
    float From = 0.0f;
    float To = 0.0f;
    float After = 0.0f;
};

// Catmull-Rom: a curve from this frame to the next that also follows the frame before
// them and the one after, so it has no corners where it meets the next curve.
[[nodiscard]] inline float CurveAt(const NeighbourFrames& frames, float fraction)
{
    const auto [before, from, to, after] = frames;
    const float linear = 0.5f * (to - before);
    const float squared = before - 2.5f * from + 2.0f * to - 0.5f * after;
    const float cubed = 0.5f * (after - before) + 1.5f * (from - to);
    return ((cubed * fraction + squared) * fraction + linear) * fraction + from;
}

// The sound at a place between frames. `read(frame, fraction, channel)` gives one channel of it.
template <typename Read>
[[nodiscard]] StereoSample SampleAt(double place, bool mono, Read&& read)
{
    const std::int64_t frame = static_cast<std::int64_t>(place);
    const float fraction = static_cast<float>(place - static_cast<double>(frame));
    StereoSample sample;
    sample.Left = read(frame, fraction, 0u);
    sample.Right = mono ? sample.Left : read(frame, fraction, 1u);
    return sample;
}
