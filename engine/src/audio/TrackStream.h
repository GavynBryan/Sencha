#pragma once

#include "TrackDecoder.h"
#include "mix/SampleRing.h"

#include <memory>

class AsyncTaskQueue;

// A track being decoded a little ahead of where it is heard, on the task threads. Main thread only.
class TrackStream
{
public:
    // The most that is decoded and not yet heard.
    static constexpr std::uint32_t kSecondsAhead = 4;
    static constexpr std::uint32_t kPiecesPerSecond = 2;

    explicit TrackStream(TrackDecoder decoder);

    // Once a frame: has the next piece decoded when there is room for it.
    void DecodeAhead(AsyncTaskQueue& tasks);
    [[nodiscard]] bool HasSamples() const { return Shared->Ring.FramesWritten() > 0; }
    // Whether all there is has been decoded, though not yet heard. Never for a track that loops.
    [[nodiscard]] bool IsAtEnd() const { return Shared->AtEnd; }
    [[nodiscard]] std::shared_ptr<SampleRing> Ring() const { return { Shared, &Shared->Ring }; }

private:
    // Outlives the stream while a task or a voice still has it.
    struct State
    {
        explicit State(TrackDecoder decoder);

        TrackDecoder Decoder; // only the task touches it, and there is one at a time
        SampleRing Ring;
        bool DecodePending = false;
        bool AtEnd = false;
    };

    std::shared_ptr<State> Shared;
};
