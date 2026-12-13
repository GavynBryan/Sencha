#pragma once

#include <math/Vec.h>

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

// The acceleration plus the wind's pull, `windGain` per m/s of wind, rounded once a component:
// the same bits wherever it is inlined (docs/particles/runtime.md, "Workers").
[[nodiscard]] inline Vec3d ParticlePullOf(const Vec3d& acceleration, const Vec3d& wind, float windGain)
{
    return { std::fma(wind.X, windGain, acceleration.X), std::fma(wind.Y, windGain, acceleration.Y),
             std::fma(wind.Z, windGain, acceleration.Z) };
}

// `base + v * gain`, rounded once a component however the caller is inlined.
[[nodiscard]] inline Vec3d ParticleScaledSum(const Vec3d& base, const Vec3d& v, float gain)
{
    return { std::fma(v.X, gain, base.X), std::fma(v.Y, gain, base.Y), std::fma(v.Z, gain, base.Z) };
}
