#pragma once

#include <audio/AudioClip.h>

#include <cstdint>
#include <memory>

// The clips of one sound, played as if they were one recording: the start once, the body
// once or round and round, then the end. Only the body has to be there.
struct SoundClips
{
    const AudioClip* Start = nullptr;
    const AudioClip* Body = nullptr;
    const AudioClip* End = nullptr;
    bool Looping = false;
    float LoopBeginsAt = 0.0f; // how much of the body a loop passes over the first time round, 0 to 1

    [[nodiscard]] bool BeginsPartWay() const
    {
        return Looping && Start == nullptr && LoopBeginsAt > 0.0f && LoopBeginsAt < 1.0f;
    }

    // Mono or stereo, and all of one sample rate and channel count, so one runs into the
    // next with nothing to convert.
    [[nodiscard]] bool IsPlayable() const
    {
        return Body != nullptr && Body->FrameCount() > 0 && Body->SampleRate > 0 && Body->ChannelCount <= 2
            && RunsInto(Start) && RunsInto(End);
    }

private:
    [[nodiscard]] bool RunsInto(const AudioClip* other) const
    {
        return other == nullptr
            || (other->FrameCount() > 0 && other->SampleRate == Body->SampleRate
                && other->ChannelCount == Body->ChannelCount);
    }
};

struct SharedSoundClips
{
    std::shared_ptr<const AudioClip> Start{};
    std::shared_ptr<const AudioClip> Body{};
    std::shared_ptr<const AudioClip> End{};
    bool Looping = false;
    float LoopBeginsAt = 0.0f;

    [[nodiscard]] SoundClips View() const
    {
        return SoundClips{ Start.get(), Body.get(), End.get(), Looping, LoopBeginsAt };
    }
};
