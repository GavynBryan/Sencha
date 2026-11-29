#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

inline constexpr std::size_t kParticleTableSamples = 32;

// A value over a particle's normalised life, held as samples at evenly spaced
// points from 0 to 1 inclusive. Between samples it is linear; a life outside
// [0, 1] reads the nearer end sample.
template <typename T>
struct ParticleLifetimeTable
{
    std::array<T, kParticleTableSamples> Samples{};

    [[nodiscard]] T Evaluate(float life) const
    {
        constexpr float kLastSample = static_cast<float>(kParticleTableSamples - 1);
        const float position = std::clamp(life, 0.0f, 1.0f) * kLastSample;
        const std::size_t below = std::min(static_cast<std::size_t>(position), kParticleTableSamples - 2);
        const float along = position - static_cast<float>(below);
        return Samples[below] + (Samples[below + 1] - Samples[below]) * along;
    }
};

// An authored point of a curve over life: `At` from 0 to 1.
template <typename T>
struct ParticleCurveKey
{
    float At = 0.0f;
    T Value{};
};

// The table a curve's keys bake to, the one evaluation the runtime and every
// view of the curve share: piecewise linear through the keys, flat before the
// first and after the last. `keys` are ordered by At, strictly increasing; none
// leaves the table at T{}.
template <typename T>
[[nodiscard]] ParticleLifetimeTable<T> BakeParticleLifetimeTable(std::span<const ParticleCurveKey<T>> keys)
{
    ParticleLifetimeTable<T> table;
    if (keys.empty())
        return table;
    for (std::size_t sample = 0; sample < kParticleTableSamples; ++sample)
    {
        const float life = static_cast<float>(sample) / static_cast<float>(kParticleTableSamples - 1);
        if (life <= keys.front().At)
        {
            table.Samples[sample] = keys.front().Value;
            continue;
        }
        if (life >= keys.back().At)
        {
            table.Samples[sample] = keys.back().Value;
            continue;
        }
        std::size_t after = 1;
        while (keys[after].At < life)
            ++after;
        const ParticleCurveKey<T>& start = keys[after - 1];
        const ParticleCurveKey<T>& end = keys[after];
        table.Samples[sample] = start.Value + (end.Value - start.Value) * ((life - start.At) / (end.At - start.At));
    }
    return table;
}
