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

StereoSample ClipReader::Take(double clipFrames)
{
    const std::int64_t frame = static_cast<std::int64_t>(Place);
    const float fraction = static_cast<float>(Place - static_cast<double>(frame));
    StereoSample sample;
    sample.Left = Between(frame, fraction, 0);
    sample.Right = IsMono() ? sample.Left : Between(frame, fraction, 1);

    Skip(clipFrames);
    return sample;
}

void ClipReader::Skip(double clipFrames)
{
    Place += clipFrames;
    if (Looping && Place >= static_cast<double>(FrameCount))
        Place = std::fmod(Place, static_cast<double>(FrameCount));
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

// Catmull-Rom: a curve from this frame to the next that also follows the frame before
// them and the one after, so it has no corners where it meets the next curve.
float ClipReader::Between(std::int64_t frame, float fraction, std::uint32_t channel) const
{
    const float from = At(frame, channel);
    if (fraction == 0.0f)
        return from;
    const float before = At(frame - 1, channel);
    const float to = At(frame + 1, channel);
    const float after = At(frame + 2, channel);
    const float linear = 0.5f * (to - before);
    const float squared = before - 2.5f * from + 2.0f * to - 0.5f * after;
    const float cubed = 0.5f * (after - before) + 1.5f * (from - to);
    return ((cubed * fraction + squared) * fraction + linear) * fraction + from;
}
