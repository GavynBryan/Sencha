#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

struct stb_vorbis;

// Turns Ogg Vorbis into samples a piece at a time. One thread at a time.
class VorbisDecoder
{
public:
    // Nothing when the bytes are not Ogg Vorbis. They outlive the decoder.
    [[nodiscard]] static std::optional<VorbisDecoder> Open(std::span<const std::byte> bytes);

    [[nodiscard]] std::uint32_t SampleRate() const;
    [[nodiscard]] std::uint8_t ChannelCount() const;
    [[nodiscard]] std::uint32_t FrameCount() const;

    // Fills whole frames of interleaved samples and returns how many. Fewer than asked for
    // only at the end.
    [[nodiscard]] std::size_t Read(std::span<std::int16_t> interleaved);
    void Rewind();

private:
    struct Close
    {
        void operator()(stb_vorbis* stream) const;
    };

    explicit VorbisDecoder(std::unique_ptr<stb_vorbis, Close> stream);

    std::unique_ptr<stb_vorbis, Close> Stream;
};
