#include "TrackStream.h"

#include <jobs/AsyncTaskQueue.h>

#include <cstdint>
#include <utility>
#include <vector>

TrackStream::State::State(TrackDecoder decoder)
    : Decoder(std::move(decoder))
    , Ring(kSecondsAhead * Decoder.SampleRate(), Decoder.ChannelCount(), Decoder.SampleRate())
{
}

TrackStream::TrackStream(TrackDecoder decoder)
    : Shared(std::make_shared<State>(std::move(decoder)))
{
}

void TrackStream::DecodeAhead(AsyncTaskQueue& tasks)
{
    const std::uint32_t frames = Shared->Ring.SampleRate() / kPiecesPerSecond;
    if (Shared->DecodePending || Shared->AtEnd || Shared->Ring.FramesOfRoom() < frames)
        return;
    Shared->DecodePending = true;
    (void)tasks.Submit<std::vector<std::int16_t>>(
        [state = Shared, samples = static_cast<std::size_t>(frames) * Shared->Ring.ChannelCount()] {
            std::vector<std::int16_t> piece(samples);
            piece.resize(state->Decoder.Read(piece) * state->Ring.ChannelCount());
            return piece;
        },
        [state = Shared, samples = static_cast<std::size_t>(frames) * Shared->Ring.ChannelCount()](
            std::vector<std::int16_t> piece) {
            state->DecodePending = false;
            state->Ring.Write(piece);
            if (piece.size() < samples)
            {
                state->AtEnd = true;
                state->Ring.Finish();
            }
        });
}
