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
    , Playing(opening != nullptr ? std::move(opening) : Loop)
    , Rate(Playing->SampleRate)
    , Channels(Playing->ChannelCount)
{
    assert(CanJoin(Playing.get(), Loop.get()));
}

std::size_t TrackDecoder::Read(std::span<std::int16_t> interleaved)
{
    std::size_t filled = 0;
    bool atStartOfLoop = false;
    while (Playing != nullptr)
    {
        if (!Decoder)
            Decoder = VorbisDecoder::Open(Playing->Vorbis);
        const std::size_t read = Decoder ? Decoder->Read(interleaved.subspan(filled)) * Channels : 0;
        filled += read;
        if (filled == interleaved.size())
            break;
        // A loop with nothing in it would go round for ever.
        if (Loop == nullptr || (atStartOfLoop && read == 0))
        {
            Playing = nullptr;
            break;
        }
        if (Playing == Loop && Decoder)
            Decoder->Rewind();
        else
            Decoder.reset();
        Playing = Loop;
        atStartOfLoop = true;
    }
    return filled / Channels;
}
