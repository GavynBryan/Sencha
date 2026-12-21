#pragma once

#include <audio/AudioClip.h>

#include <cstdint>

struct StereoSample
{
    float Left = 0.0f;
    float Right = 0.0f;
};

// Reads a clip at any speed, between its frames as well as on them. The clip
// outlives the reader.
class ClipReader
{
public:
    ClipReader() = default;
    // Mono and stereo clips only; IsPlayable says which those are.
    ClipReader(const AudioClip& clip, bool looping);

    [[nodiscard]] static bool IsPlayable(const AudioClip& clip);

    // The sound at the cursor, which then moves on by `frames` of the clip.
    StereoSample Next(double frames);

    [[nodiscard]] bool IsAtEnd() const { return !Looping && Cursor >= static_cast<double>(FrameCount); }
    [[nodiscard]] bool IsMono() const { return Channels == 1; }
    [[nodiscard]] std::uint32_t SampleRate() const { return Rate; }

private:
    [[nodiscard]] float At(std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] float Between(std::int64_t frame, float fraction, std::uint32_t channel) const;

    const std::int16_t* Samples = nullptr;
    std::int64_t FrameCount = 0;
    std::uint32_t Channels = 0;
    std::uint32_t Rate = 0;
    bool Looping = false;
    double Cursor = 0.0;
};
