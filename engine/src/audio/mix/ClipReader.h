#pragma once

#include "SoundClips.h"
#include "StereoSample.h"

#include <cstdint>

// Reads a sound's clips at any speed, between their frames as well as on them and across
// the joins. The clips outlive the reader.
class ClipReader
{
public:
    ClipReader() = default;
    // A loop goes round for good, so it never comes to the end clip.
    explicit ClipReader(const SoundClips& clips);

    // The sound at the current place, which then moves on by `clipFrames`: 1 is every
    // frame of a clip, 0.5 reads between them.
    StereoSample Take(double clipFrames);
    // Moves on without reading anything.
    void Skip(double clipFrames);

    [[nodiscard]] bool IsAtEnd() const { return !Looping && Place >= static_cast<double>(EndStarts() + End.Count); }
    [[nodiscard]] bool IsInEndClip() const { return End.Count > 0 && Place >= static_cast<double>(EndStarts()); }
    [[nodiscard]] bool IsMono() const { return Channels == 1; }
    [[nodiscard]] std::uint32_t SampleRate() const { return Rate; }

private:
    struct Frames
    {
        const std::int16_t* Samples = nullptr;
        std::int64_t Count = 0;
    };

    struct Neighbours
    {
        float Before = 0.0f;
        float From = 0.0f;
        float To = 0.0f;
        float After = 0.0f;
    };

    [[nodiscard]] static Frames FramesOf(const AudioClip* clip);
    [[nodiscard]] std::int64_t EndStarts() const { return Start.Count + Body.Count; }
    [[nodiscard]] float Read(const Frames& clip, std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] Neighbours NeighboursOf(std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] float At(std::int64_t frame, std::uint32_t channel) const;
    [[nodiscard]] float Between(std::int64_t frame, float fraction, std::uint32_t channel) const;

    Frames Start; // none once a loop has come round
    Frames Body;
    Frames End;
    std::uint32_t Channels = 0;
    std::uint32_t Rate = 0;
    bool Looping = false;
    double Place = 0.0;
};
