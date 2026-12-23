#pragma once

#include "LinearRamp.h"
#include "SampleDelay.h"

#include <cstddef>
#include <cstdint>

// One echo: what goes in comes back once, later and quieter. A new delay fades in as the old one
// fades out, because sliding from one to the other would bend the pitch.
class EchoTap
{
public:
    // Delays past `longestSeconds` are held to it.
    EchoTap(float sampleRate, float longestSeconds);

    // At no level the last delay stays, so that what is on its way fades and is not heard early.
    void Set(float delaySeconds, float level, std::uint32_t glideFrames);
    [[nodiscard]] float Process(float sample);

private:
    float SampleRate;
    SampleDelay Heard;
    std::size_t From = 1;   // frames ago
    std::size_t To = 1;
    std::size_t Wanted = 1; // waits for a change already under way
    LinearRamp ShareOfTo{ 1.0f };
    LinearRamp Level;
};
