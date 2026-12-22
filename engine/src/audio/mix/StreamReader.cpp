#include "StreamReader.h"

#include "FrameCurve.h"
#include "SampleRing.h"

#include <algorithm>

namespace
{
    constexpr double kFramesReadAhead = 2.0; // by the curve between two frames
}

StreamReader::StreamReader(SampleRing& ring)
    : Ring(&ring)
{
}

bool StreamReader::IsMono() const
{
    return Ring->ChannelCount() == 1;
}

std::uint32_t StreamReader::SampleRate() const
{
    return Ring->SampleRate();
}

void StreamReader::BeginBlock(std::size_t frames, double ringFrames)
{
    Finished = Ring->IsFinished();
    Ready = Ring->FramesReady();
    const double ahead = static_cast<double>(Ready) - Place;
    // Always leaves enough for the fade that a later block may have to begin with.
    const double needed = static_cast<double>(frames + kFadeFrames) * ringFrames + kFramesReadAhead;
    const double enoughToGoOn = needed + Ring->SampleRate() / 4.0;
    if (Finished || ahead >= enoughToGoOn)
        Supply.SetTarget(1.0f, kFadeFrames);
    else if (ahead < needed)
        Supply.SetTarget(0.0f, kFadeFrames);
}

void StreamReader::EndBlock()
{
    // The curve looks one frame back.
    Ring->GiveBackBefore(static_cast<std::int64_t>(Place) - 1);
}

StereoSample StreamReader::Take(double ringFrames)
{
    if (Supply.IsSettledAtZero())
        return {};
    const std::int64_t frame = static_cast<std::int64_t>(Place);
    const float fraction = static_cast<float>(Place - static_cast<double>(frame));
    const float supply = Supply.Take();
    StereoSample sample;
    sample.Left = Between(frame, fraction, 0) * supply;
    sample.Right = IsMono() ? sample.Left : Between(frame, fraction, 1) * supply;
    Skip(ringFrames);
    return sample;
}

void StreamReader::Skip(double ringFrames)
{
    Place = std::min(Place + ringFrames, static_cast<double>(Ready));
}

float StreamReader::At(std::int64_t frame, std::uint32_t channel) const
{
    return frame >= 0 && frame < Ready ? Ring->At(frame, channel) : 0.0f;
}

float StreamReader::Between(std::int64_t frame, float fraction, std::uint32_t channel) const
{
    if (fraction == 0.0f)
        return At(frame, channel);
    return CurveAt({ At(frame - 1, channel), At(frame, channel), At(frame + 1, channel), At(frame + 2, channel) },
                   fraction);
}
