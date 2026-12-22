#pragma once

// Two-pole low pass (Butterworth, 12 dB an octave) as a state-variable filter,
// which stays stable while its cutoff moves.
class LowPassFilter
{
public:
    // The cutoff in the form Process takes, worked out once rather than every sample.
    [[nodiscard]] static float CoefficientFor(float cutoffHz, float sampleRate);

    // Begins as if `sample` had been coming in all along, so switching the filter
    // on part way through a sound does not jump.
    void Settle(float sample)
    {
        Band = 0.0f;
        Low = sample;
    }

    float Process(float sample, float coefficient)
    {
        constexpr float kDamping = 1.41421356f;
        const float scale = 1.0f / (1.0f + coefficient * (coefficient + kDamping));
        const float high = sample - Low;
        const float band = scale * (Band + coefficient * high);
        const float low = Low + coefficient * band;
        Band = 2.0f * band - Band;
        Low = 2.0f * low - Low;
        return low;
    }

private:
    float Band = 0.0f;
    float Low = 0.0f;
};
