#include <audio/AudioClipLoader.h>

#include "VorbisDecoder.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_iostream.h>

#include <utility>

std::optional<AudioClip> LoadAudioClipFromWavBytes(std::span<const std::byte> bytes)
{
    SDL_IOStream* io = SDL_IOFromConstMem(bytes.data(), bytes.size());
    if (!io)
        return std::nullopt;

    SDL_AudioSpec spec{};
    uint8_t*      rawData  = nullptr;
    uint32_t      rawBytes = 0;

    if (!SDL_LoadWAV_IO(io, /*closeio*/ true, &spec, &rawData, &rawBytes))
        return std::nullopt;

    // Convert whatever SDL decoded to Sint16 interleaved PCM.
    // SDL_AudioStream handles format conversion so we can push raw data through
    // it and pull Sint16 samples out.
    SDL_AudioSpec srcSpec = spec;
    SDL_AudioSpec dstSpec{};
    dstSpec.format   = SDL_AUDIO_S16;
    dstSpec.channels = spec.channels;
    dstSpec.freq     = spec.freq;

    SDL_AudioStream* conv = SDL_CreateAudioStream(&srcSpec, &dstSpec);
    if (!conv)
    {
        SDL_free(rawData);
        return std::nullopt;
    }

    bool ok = SDL_PutAudioStreamData(conv, rawData, static_cast<int>(rawBytes));
    SDL_free(rawData);

    if (!ok)
    {
        SDL_DestroyAudioStream(conv);
        return std::nullopt;
    }

    SDL_FlushAudioStream(conv);

    const int available = SDL_GetAudioStreamAvailable(conv);
    if (available <= 0)
    {
        SDL_DestroyAudioStream(conv);
        return std::nullopt;
    }

    const uint32_t sampleCount = static_cast<uint32_t>(available) / sizeof(int16_t);

    AudioClip clip;
    clip.SampleRate   = static_cast<uint32_t>(spec.freq);
    clip.ChannelCount = static_cast<uint8_t>(spec.channels);
    clip.Samples.resize(sampleCount);

    const int got = SDL_GetAudioStreamData(conv,
                                           clip.Samples.data(),
                                           available);
    SDL_DestroyAudioStream(conv);

    if (got <= 0)
        return std::nullopt;

    clip.Samples.resize(static_cast<uint32_t>(got) / sizeof(int16_t));
    return clip;
}

std::optional<AudioClip> LoadAudioClipFromOggBytes(std::span<const std::byte> bytes)
{
    std::optional<VorbisDecoder> decoder = VorbisDecoder::Open(bytes);
    if (!decoder)
        return std::nullopt;
    AudioClip clip;
    clip.SampleRate = decoder->SampleRate();
    clip.ChannelCount = decoder->ChannelCount();
    clip.Samples.resize(static_cast<std::size_t>(decoder->FrameCount()) * clip.ChannelCount);
    clip.Samples.resize(decoder->Read(clip.Samples) * clip.ChannelCount);
    return clip.IsValid() ? std::optional(std::move(clip)) : std::nullopt;
}

std::optional<CompressedClip> LoadCompressedClipFromOggBytes(std::span<const std::byte> bytes)
{
    const std::optional<VorbisDecoder> decoder = VorbisDecoder::Open(bytes);
    if (!decoder)
        return std::nullopt;
    CompressedClip clip;
    clip.Vorbis.assign(bytes.begin(), bytes.end());
    clip.SampleRate = decoder->SampleRate();
    clip.ChannelCount = decoder->ChannelCount();
    clip.FrameCount = decoder->FrameCount();
    return clip.IsValid() ? std::optional(std::move(clip)) : std::nullopt;
}
