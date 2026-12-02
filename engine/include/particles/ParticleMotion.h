#pragma once

#include <cmath>

// The exact motion under constant acceleration a and linear drag k
// (dv/dt = a - k v) over `seconds`: v' = v e + a f and x' = x + v f + a g, so any
// split of an interval into steps lands where the whole interval does.
struct ParticleMotionStep
{
    float Decay = 1.0f;
    float VelocityGain = 0.0f;
    float AccelerationGain = 0.0f;
};

[[nodiscard]] inline ParticleMotionStep ParticleMotionOver(float drag, float seconds)
{
    const double k = drag;
    const double t = seconds;
    const double kt = k * t;
    // Below this the closed forms cancel catastrophically; the series is exact to float there.
    if (kt < 1.0e-3)
    {
        return { static_cast<float>(std::exp(-kt)), static_cast<float>(t * (1.0 - kt / 2.0 + kt * kt / 6.0)),
                 static_cast<float>(t * t * 0.5 * (1.0 - kt / 3.0 + kt * kt / 12.0)) };
    }
    const double decay = std::exp(-kt);
    const double gain = (1.0 - decay) / k;
    return { static_cast<float>(decay), static_cast<float>(gain), static_cast<float>((t - gain) / k) };
}
