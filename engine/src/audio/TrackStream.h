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

    explicit TrackStream(TrackDecoder decoder);

    // Once a frame: has the next piece decoded when there is room for it.
    void DecodeAhead(AsyncTaskQueue& tasks);
    // Whether there is enough to start playing.
    [[nodiscard]] bool HasBegun() const { return Decoding->Ring.FramesWritten() > 0; }
    [[nodiscard]] std::shared_ptr<SampleRing> Samples() const { return { Decoding, &Decoding->Ring }; }

private:
    // Outlives the stream while a task or a voice still has it.
    struct State
    {
        explicit State(TrackDecoder decoder);

        TrackDecoder Decoder; // the task's while TaskOut, and otherwise nobody's
        SampleRing Ring;
        bool TaskOut = false;
        bool AtEnd = false;
    };

    std::shared_ptr<State> Decoding;
};
