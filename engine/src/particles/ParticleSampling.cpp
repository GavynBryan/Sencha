#include <particles/ParticleSampling.h>

#include <core/hash/SplitMix64.h>
#include <math/GradientNoise.h>
#include <math/geometry/3d/ConeScatter.h>

#include <algorithm>
#include <cmath>

std::uint32_t ParticleSeed(std::uint64_t effectSeed, std::uint32_t emitter, std::uint32_t serial)
{
    std::uint64_t state = effectSeed ^ (static_cast<std::uint64_t>(emitter) << 32 | serial);
    state = SplitMix64(state) ^ effectSeed;
    return static_cast<std::uint32_t>(SplitMix64(state) >> 32);
}

ParticleSpawnSample SampleParticleSpawn(const ParticleEmitterDefinition& emitter, const Vec3d& axis,
                                        std::uint32_t seed)
{
    const Vec3d direction = DirectionInCap(axis, emitter.ConeCosine, ParticleUnit(seed, ParticleDraw::DirectionU),
                                           ParticleUnit(seed, ParticleDraw::DirectionV));
    ParticleSpawnSample sample;
    sample.Velocity = direction * emitter.Speed.At(ParticleUnit(seed, ParticleDraw::Speed));
    sample.Lifetime = emitter.Lifetime.At(ParticleUnit(seed, ParticleDraw::Lifetime));
    if (emitter.Shape == ParticleSpawnShape::Sphere)
        sample.Offset = direction * (emitter.Radius * std::cbrt(ParticleUnit(seed, ParticleDraw::Radius)));
    return sample;
}

Vec3d ParticleTurbulenceBetween(const ParticleEmitterDefinition& emitter, std::uint32_t seed, float from, float to)
{
    // A phase of its own keeps particles from wandering back to their paths together.
    constexpr double kPhaseSpan = 256.0;
    const double phase = ParticleUnit(seed, ParticleDraw::TurbulencePhase) * kPhaseSpan;
    const double start = phase + static_cast<double>(from) * emitter.TurbulenceFrequency;
    const double end = phase + static_cast<double>(to) * emitter.TurbulenceFrequency;
    return Vec3d(static_cast<float>(GradientNoiseChange(seed, 0, start, end)),
                 static_cast<float>(GradientNoiseChange(seed, 1, start, end)),
                 static_cast<float>(GradientNoiseChange(seed, 2, start, end)))
         * emitter.Turbulence;
}
