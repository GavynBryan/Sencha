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

    // Around each block of at most `frames` calls to Take or Skip, each moving on by `step` ring frames.
    void BeginBlock(std::size_t frames, double step);
    void EndBlock();

    // The sound at the current place, which then moves on by `step`.
    StereoSample Take(double step);
    void Skip(double step);

    [[nodiscard]] bool IsAtEnd() const { return Finished && Position >= static_cast<double>(Ready); }
    [[nodiscard]] bool IsMono() const;
    [[nodiscard]] std::uint32_t SampleRate() const;

private:
    [[nodiscard]] float At(std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] float Between(std::int64_t frame, float fraction, std::uint32_t channel) const;

    SampleRing* Ring;
    // As they were when the block began.
    std::int64_t Ready = 0;
    bool Finished = false;
    double Position = 0.0;
    LinearRamp StarveFade{ 1.0f };
};
