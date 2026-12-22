#pragma once

#include "VorbisDecoder.h"

#include <audio/CompressedClip.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

// A track's opening and its loop, decoded as one recording. One thread at a time.
class TrackDecoder
{
public:
    // Mono or stereo, and both alike when there are two. Either may be null, not both.
    [[nodiscard]] static bool CanJoin(const CompressedClip* opening, const CompressedClip* loop);

    TrackDecoder(std::shared_ptr<const CompressedClip> opening, std::shared_ptr<const CompressedClip> loop);

    [[nodiscard]] std::uint32_t SampleRate() const { return Rate; }
    [[nodiscard]] std::uint32_t ChannelCount() const { return Channels; }

    // Fills whole frames of interleaved samples and returns how many. Fewer than asked for only
    // at the end, which a loop never comes to.
    [[nodiscard]] std::size_t Read(std::span<std::int16_t> interleaved);

private:
    std::shared_ptr<const CompressedClip> Loop;
    std::shared_ptr<const CompressedClip> Playing; // the opening, then the loop; null at the end
    std::uint32_t Rate;
    std::uint32_t Channels;
    std::optional<VorbisDecoder> Decoder; // of Playing, opened when it is first read
};
