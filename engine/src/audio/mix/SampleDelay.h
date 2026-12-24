#pragma once

#include <cstddef>
#include <vector>

// Gives back each sample a set number of frames after it went in.
class SampleDelay
{
public:
    explicit SampleDelay(std::size_t frames)
        : Samples(frames)
    {
    }

    [[nodiscard]] std::size_t Frames() const { return Samples.size(); }
    // What went in Frames() ago. Push takes its place.
    [[nodiscard]] float Oldest() const { return Samples[Next]; }
    // What went in `frames` ago, from 1 for the last to Frames().
    [[nodiscard]] float Ago(std::size_t frames) const
    {
        return Samples[Next >= frames ? Next - frames : Next + Samples.size() - frames];
    }

    void Push(float sample)
    {
        Samples[Next] = sample;
        if (++Next == Samples.size())
            Next = 0;
    }

private:
    std::vector<float> Samples;
    std::size_t Next = 0;
};
