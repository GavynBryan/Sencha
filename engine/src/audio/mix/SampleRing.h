#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

// Samples on their way from one thread, which writes them as they are decoded, to the device's,
// which gives back the room once they are heard. Neither waits for the other.
class SampleRing
{
public:
    SampleRing(std::uint32_t frames, std::uint32_t channels, std::uint32_t sampleRate);

    [[nodiscard]] std::uint32_t ChannelCount() const { return Channels; }
    [[nodiscard]] std::uint32_t SampleRate() const { return Rate; }

    // The writer's side.

    [[nodiscard]] std::uint32_t FramesOfRoom() const;
    // Whole interleaved frames, no more than there is room for.
    void Write(std::span<const std::int16_t> interleaved);
    // Nothing more is coming.
    void Finish();
    [[nodiscard]] std::uint64_t FramesWritten() const { return Written.load(std::memory_order_relaxed); }

    // The device's side. Frames are counted from the first ever written.

    // Read before FramesReady, which is then the last word on how many there are.
    [[nodiscard]] bool IsFinished() const { return Finished.load(std::memory_order_acquire); }
    [[nodiscard]] std::int64_t FramesReady() const;
    // A frame that is ready and has not been given back.
    [[nodiscard]] float At(std::int64_t frame, std::uint32_t channel) const;
    void GiveBackBefore(std::int64_t frame);

private:
    const std::uint32_t Channels;
    const std::uint32_t Rate;
    std::vector<std::int16_t> Samples;
    std::atomic<std::uint64_t> Written{ 0 };
    std::atomic<std::uint64_t> GivenBack{ 0 };
    std::atomic<bool> Finished{ false };
};
