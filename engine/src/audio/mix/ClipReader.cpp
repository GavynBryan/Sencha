#include "ClipReader.h"

#include <cassert>
#include <cmath>

ClipReader::ClipReader(const AudioClip& clip, bool looping)
    : Samples(clip.Samples.data())
    , FrameCount(clip.FrameCount())
    , Channels(clip.ChannelCount)
    , Rate(clip.SampleRate)
    , Looping(looping)
{
    assert(IsPlayable(clip));
}

bool ClipReader::IsPlayable(const AudioClip& clip)
{
    return clip.IsValid() && clip.ChannelCount <= 2 && clip.FrameCount() > 0;
}

StereoSample ClipReader::Next(double frames)
{
    const std::int64_t frame = static_cast<std::int64_t>(Cursor);
    const float fraction = static_cast<float>(Cursor - static_cast<double>(frame));
    StereoSample sample;
    sample.Left = Between(frame, fraction, 0);
    sample.Right = IsMono() ? sample.Left : Between(frame, fraction, 1);

    Cursor += frames;
    if (Looping && Cursor >= static_cast<double>(FrameCount))
        Cursor = std::fmod(Cursor, static_cast<double>(FrameCount));
    return sample;
}

// A loop's neighbours wrap round, so its seam is as smooth as its middle.
float ClipReader::At(std::int64_t frame, std::uint32_t channel) const
{
    if (Looping)
        frame = (frame + FrameCount) % FrameCount;
    else if (frame < 0 || frame >= FrameCount)
        return 0.0f;
    constexpr float kFullScale = 1.0f / 32768.0f;
    return static_cast<float>(Samples[frame * Channels + channel]) * kFullScale;
}

// The cubic through the two frames either side, sloped by the ones beyond them.
float ClipReader::Between(std::int64_t frame, float fraction, std::uint32_t channel) const
{
    const float from = At(frame, channel);
    if (fraction == 0.0f)
        return from;
    const float before = At(frame - 1, channel);
    const float to = At(frame + 1, channel);
    const float after = At(frame + 2, channel);
    const float slope = 0.5f * (to - before);
    const float bend = before - 2.5f * from + 2.0f * to - 0.5f * after;
    const float twist = 0.5f * (after - before) + 1.5f * (from - to);
    return ((twist * fraction + bend) * fraction + slope) * fraction + from;
}
