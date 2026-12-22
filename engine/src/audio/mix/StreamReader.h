#pragma once

#include "LinearRamp.h"
#include "StereoSample.h"

#include <cstddef>
#include <cstdint>

class SampleRing;

// Reads a sound that is still being decoded, at any speed. When too little has arrived it fades
// out and waits where it is, and fades back in once there is enough to go on with.
class StreamReader
{
public:
    // The ring outlives the reader.
    explicit StreamReader(SampleRing& ring);

    // Around each block, which will Take or Skip `frames` times `ringFrames` at most.
    void BeginBlock(std::size_t frames, double ringFrames);
    void EndBlock();

    // The sound at the current place, which then moves on by `ringFrames`.
    StereoSample Take(double ringFrames);
    void Skip(double ringFrames);

    [[nodiscard]] bool IsAtEnd() const { return Finished && Place >= static_cast<double>(Ready); }
    [[nodiscard]] bool IsMono() const;
    [[nodiscard]] std::uint32_t SampleRate() const;

private:
    [[nodiscard]] float At(std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] float Between(std::int64_t frame, float fraction, std::uint32_t channel) const;

    SampleRing* Ring;
    // As they were when the block began.
    std::int64_t Ready = 0;
    bool Finished = false;
    double Place = 0.0;
    LinearRamp Supply{ 1.0f };
};
