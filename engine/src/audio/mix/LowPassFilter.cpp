#include "LowPassFilter.h"

#include <algorithm>
#include <cmath>
#include <numbers>

float LowPassFilter::CoefficientFor(float cutoffHz, float sampleRate)
{
    // The tangent runs away as the cutoff nears half the sample rate.
    const float highest = sampleRate * 0.45f;
    return std::tan(std::numbers::pi_v<float> * std::clamp(cutoffHz, 10.0f, highest) / sampleRate);
}
