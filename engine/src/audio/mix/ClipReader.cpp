#include "ClipReader.h"

#include <cassert>
#include <cmath>

ClipReader::ClipReader(const SoundClips& clips)
    : Start(FramesOf(clips.Start))
    , Body(FramesOf(clips.Body))
    , End(clips.Looping ? Frames{} : FramesOf(clips.End))
    , Channels(clips.Body->ChannelCount)
    , Rate(clips.Body->SampleRate)
    , Looping(clips.Looping)
{
    assert(clips.IsPlayable());
}

ClipReader::Frames ClipReader::FramesOf(const AudioClip* clip)
{
    return clip != nullptr ? Frames{ clip->Samples.data(), clip->FrameCount() } : Frames{};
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
    if (Looping && Place >= static_cast<double>(EndStarts()))
    {
        Place = std::fmod(Place - static_cast<double>(Start.Count), static_cast<double>(Body.Count));
        Start = {};
    }
}

float ClipReader::Read(const Frames& clip, std::int64_t frame, std::uint32_t channel) const
{
    constexpr float kFullScale = 1.0f / 32768.0f;
    return static_cast<float>(clip.Samples[frame * Channels + channel]) * kFullScale;
}

ClipReader::Neighbours ClipReader::NeighboursOf(std::int64_t frame, std::uint32_t channel) const
{
    // Nearly every frame is well inside the body, where there is no join to look across.
    const std::int64_t inBody = frame - Start.Count;
    if (inBody >= 1 && inBody + 2 < Body.Count)
        return { Read(Body, inBody - 1, channel), Read(Body, inBody, channel), Read(Body, inBody + 1, channel),
                 Read(Body, inBody + 2, channel) };
    return { At(frame - 1, channel), At(frame, channel), At(frame + 1, channel), At(frame + 2, channel) };
}

// Neighbours are looked for across a join and round a loop, so both are as smooth as the
// middle of a clip.
float ClipReader::At(std::int64_t frame, std::uint32_t channel) const
{
    if (frame < 0 && Looping && Start.Count == 0)
        frame += Body.Count;
    if (frame < 0)
        return 0.0f;
    if (frame < Start.Count)
        return Read(Start, frame, channel);
    frame -= Start.Count;
    if (Looping)
        return Read(Body, frame % Body.Count, channel);
    if (frame < Body.Count)
        return Read(Body, frame, channel);
    frame -= Body.Count;
    return frame < End.Count ? Read(End, frame, channel) : 0.0f;
}

// Catmull-Rom: a curve from this frame to the next that also follows the frame before
// them and the one after, so it has no corners where it meets the next curve.
float ClipReader::Between(std::int64_t frame, float fraction, std::uint32_t channel) const
{
    if (fraction == 0.0f)
        return At(frame, channel);
    const auto [before, from, to, after] = NeighboursOf(frame, channel);
    const float linear = 0.5f * (to - before);
    const float squared = before - 2.5f * from + 2.0f * to - 0.5f * after;
    const float cubed = 0.5f * (after - before) + 1.5f * (from - to);
    return ((cubed * fraction + squared) * fraction + linear) * fraction + from;
}
