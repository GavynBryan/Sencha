#include "TrackDecoder.h"

#include <cassert>
#include <utility>

bool TrackDecoder::CanJoin(const CompressedClip* opening, const CompressedClip* loop)
{
    const CompressedClip* any = opening != nullptr ? opening : loop;
    if (any == nullptr || !any->IsValid() || any->ChannelCount > 2)
        return false;
    return loop == nullptr
        || (loop->IsValid() && loop->SampleRate == any->SampleRate && loop->ChannelCount == any->ChannelCount);
}

TrackDecoder::TrackDecoder(std::shared_ptr<const CompressedClip> opening, std::shared_ptr<const CompressedClip> loop)
    : Loop(std::move(loop))
    , Source(opening != nullptr ? std::move(opening) : Loop)
    , Rate(Source->SampleRate)
    , Channels(Source->ChannelCount)
{
    assert(CanJoin(Source.get(), Loop.get()));
}

std::size_t TrackDecoder::Read(std::span<std::int16_t> interleaved)
{
    std::size_t filled = 0;
    bool hasRestarted = false;
    while (Source != nullptr)
    {
        if (!Decoder)
            Decoder = VorbisDecoder::Open(Source->Vorbis);
        const std::size_t read = Decoder ? Decoder->Read(interleaved.subspan(filled)) * Channels : 0;
        filled += read;
        if (filled == interleaved.size())
            break;
        // A loop with nothing in it would go round for ever.
        if (Loop == nullptr || (hasRestarted && read == 0))
        {
            Source = nullptr;
            break;
        }
        if (Source == Loop && Decoder)
            Decoder->Rewind();
        else
            Decoder.reset();
        Source = Loop;
        hasRestarted = true;
    }
    return filled / Channels;
}
