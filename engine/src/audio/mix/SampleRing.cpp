#include "SampleRing.h"

#include "StereoSample.h"

#include <algorithm>
#include <cassert>

SampleRing::SampleRing(std::uint32_t frames, std::uint32_t channels, std::uint32_t sampleRate)
    : Channels(channels)
    , Rate(sampleRate)
    , Samples(static_cast<std::size_t>(frames) * channels)
{
    assert(frames > 0 && channels > 0 && sampleRate > 0);
}

std::uint32_t SampleRing::FramesOfRoom() const
{
    const std::uint64_t held = Written.load(std::memory_order_relaxed) - GivenBack.load(std::memory_order_acquire);
    return static_cast<std::uint32_t>(Samples.size() / Channels - held);
}

void SampleRing::Write(std::span<const std::int16_t> interleaved)
{
    assert(interleaved.size() % Channels == 0 && interleaved.size() / Channels <= FramesOfRoom());
    const std::uint64_t written = Written.load(std::memory_order_relaxed);
    const std::size_t at = static_cast<std::size_t>(written * Channels % Samples.size());
    const std::size_t beforeWrap = std::min(interleaved.size(), Samples.size() - at);
    std::ranges::copy(interleaved.first(beforeWrap), Samples.begin() + static_cast<std::ptrdiff_t>(at));
    std::ranges::copy(interleaved.subspan(beforeWrap), Samples.begin());
    // Hands the samples above to the device.
    Written.store(written + interleaved.size() / Channels, std::memory_order_release);
}

void SampleRing::Finish()
{
    Finished.store(true, std::memory_order_release);
}

std::int64_t SampleRing::FramesReadable() const
{
    return static_cast<std::int64_t>(Written.load(std::memory_order_acquire));
}

float SampleRing::At(std::int64_t frame, std::uint32_t channel) const
{
    return SampleToFloat(Samples[(static_cast<std::size_t>(frame) * Channels + channel) % Samples.size()]);
}

void SampleRing::GiveBackBefore(std::int64_t frame)
{
    GivenBack.store(static_cast<std::uint64_t>(std::max<std::int64_t>(frame, 0)), std::memory_order_release);
}
