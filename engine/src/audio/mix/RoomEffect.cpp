#include "RoomEffect.h"

#include <math/FiniteOr.h>

#include <algorithm>
#include <numbers>

namespace
{
    constexpr float kRoomGlideSeconds = 0.1f;
    constexpr float kLevelGlideSeconds = 0.01f;
}

RoomEffect::RoomEffect(float sampleRate)
    : SampleRate(sampleRate)
    , Ringing(sampleRate)
    , Echo(sampleRate, kLongestEchoSeconds)
    , FilterCoefficient(LowPassFilter::CoefficientFor(kUnfilteredHz, sampleRate))
{
}

void RoomEffect::SetRoom(const RoomSound& room)
{
    const std::uint32_t glide = static_cast<std::uint32_t>(SampleRate * kRoomGlideSeconds);
    Ringing.Set({ .Seconds = room.RingSeconds, .HighShare = room.RingHighShare, .Level = room.RingLevel }, glide);
    Echo.Set(room.EchoSeconds, room.EchoLevel, glide);
}

void RoomEffect::SetLevel(float gain, float lowPassHz)
{
    const std::uint32_t glide = static_cast<std::uint32_t>(SampleRate * kLevelGlideSeconds);
    Gain.SetTarget(std::max(0.0f, FiniteOr(gain, 0.0f)), glide);
    const float cutoff = std::min(FiniteOr(lowPassHz, kUnfilteredHz), kUnfilteredHz);
    FilterCoefficient.SetTarget(LowPassFilter::CoefficientFor(cutoff, SampleRate), glide);
}

void RoomEffect::AddTo(std::span<float> stereo, std::span<const float> sent)
{
    constexpr float kHalfEach = std::numbers::sqrt2_v<float> * 0.5f;
    for (std::size_t frame = 0; frame < sent.size(); ++frame)
    {
        const float echo = Echo.Process(sent[frame]);
        const StereoSample ringing = Ringing.Process(sent[frame] + echo);
        const float gain = Gain.Take();
        const float coefficient = FilterCoefficient.Take();
        stereo[frame * 2] += FilterLeft.Process(ringing.Left + echo * kHalfEach, coefficient) * gain;
        stereo[frame * 2 + 1] += FilterRight.Process(ringing.Right + echo * kHalfEach, coefficient) * gain;
    }
}
