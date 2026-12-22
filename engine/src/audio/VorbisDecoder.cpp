#include "VorbisDecoder.h"

// stb_vorbis is plain C designed for single-TU inclusion, and this is
// the one. No stdio decoders: recordings arrive as bytes.
//
// The -isystem path suppresses warnings the front end attributes to the
// header, but -Wmaybe-uninitialized is raised by an optimization pass after
// inlining has erased that attribution, so at -O2 and above it reports against
// this TU. Silence it around the include only.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif

#define STB_VORBIS_NO_STDIO
#include <stb_vorbis.c>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <limits>
#include <utility>

void VorbisDecoder::Close::operator()(stb_vorbis* stream) const
{
    stb_vorbis_close(stream);
}

VorbisDecoder::VorbisDecoder(std::unique_ptr<stb_vorbis, Close> stream)
    : Stream(std::move(stream))
{
}

std::optional<VorbisDecoder> VorbisDecoder::Open(std::span<const std::byte> bytes)
{
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return std::nullopt;
    int error = 0;
    std::unique_ptr<stb_vorbis, Close> stream(stb_vorbis_open_memory(
        reinterpret_cast<const unsigned char*>(bytes.data()), static_cast<int>(bytes.size()), &error, nullptr));
    if (stream == nullptr)
        return std::nullopt;
    return VorbisDecoder(std::move(stream));
}

std::uint32_t VorbisDecoder::SampleRate() const
{
    return stb_vorbis_get_info(Stream.get()).sample_rate;
}

std::uint8_t VorbisDecoder::ChannelCount() const
{
    return static_cast<std::uint8_t>(stb_vorbis_get_info(Stream.get()).channels);
}

std::uint32_t VorbisDecoder::FrameCount() const
{
    return stb_vorbis_stream_length_in_samples(Stream.get());
}

std::size_t VorbisDecoder::Read(std::span<std::int16_t> interleaved)
{
    const int frames = stb_vorbis_get_samples_short_interleaved(Stream.get(), ChannelCount(), interleaved.data(),
                                                                static_cast<int>(interleaved.size()));
    return static_cast<std::size_t>(frames);
}

void VorbisDecoder::Rewind()
{
    (void)stb_vorbis_seek_start(Stream.get());
}
