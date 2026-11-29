#pragma once

#include <core/hash/SplitMix64.h>
#include <math/Vec.h>
#include <particles/ParticleEffect.h>

#include <algorithm>
#include <cstdint>

// The independent draws one particle's seed makes. Each is a stateless
// function of the seed and the draw, so the values a particle starts with and
// those derived when it is drawn agree without being stored.
enum class ParticleDraw : std::uint32_t
{
    Lifetime,
    Speed,
    DirectionU,
    DirectionV,
    Radius,
    Size,
    Rotation,
    Spin,
    Frame,
    TurbulencePhase,
    ContactEffect,
    TumbleAxisU,
    TumbleAxisV,
};

// Inline, as extraction draws several per particle.
[[nodiscard]] inline float ParticleUnit(std::uint32_t seed, ParticleDraw draw)
{
    std::uint64_t state = (static_cast<std::uint64_t>(seed) << 32) | static_cast<std::uint32_t>(draw);
    return static_cast<float>(SplitMix64(state) >> 40) * (1.0f / 16777216.0f);
}

// The seed of an effect's emitter's `serial`th particle.
[[nodiscard]] std::uint32_t ParticleSeed(std::uint64_t effectSeed, std::uint32_t emitter, std::uint32_t serial);

struct ParticleSpawnSample
{
    Vec3d Offset = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
    float Lifetime = 1.0f;
};

// Where a particle starts relative to its emitter, and how it moves off, with
// `axis` the emitter's unit normal.
[[nodiscard]] ParticleSpawnSample SampleParticleSpawn(const ParticleEmitterDefinition& emitter, const Vec3d& axis,
                                                      std::uint32_t seed);

// What a particle shows `turning` seconds after it started turning (its age, or
// the age it came to rest at), in a life of which `life` is the fraction gone.
struct ParticleAppearance
{
    float HalfSize = 0.0f;
    float Rotation = 0.0f;
    std::uint32_t Frame = 0;
};

// How far a particle of `emitter` wanders from its path between two ages of its life.
[[nodiscard]] Vec3d ParticleTurbulenceBetween(const ParticleEmitterDefinition& emitter, std::uint32_t seed, float from,
                                              float to);

// Half its size `life` of the way through its life: a quad's half side, a
// ribbon's half width, the radius of the sphere a mesh particle is scaled into.
[[nodiscard]] inline float ParticleHalfSize(const ParticleEmitterDefinition& emitter, std::uint32_t seed, float life)
{
    return 0.5f * emitter.Size.At(ParticleUnit(seed, ParticleDraw::Size)) * emitter.SizeOverLife.Evaluate(life);
}

// Its turn in radians `turning` seconds after it started turning.
[[nodiscard]] inline float ParticleTurnAt(const ParticleEmitterDefinition& emitter, std::uint32_t seed, float turning)
{
    return emitter.Rotation.At(ParticleUnit(seed, ParticleDraw::Rotation))
         + emitter.Spin.At(ParticleUnit(seed, ParticleDraw::Spin)) * turning;
}

// Its flipbook frame, drawn only when the emitter starts on more than one.
[[nodiscard]] inline std::uint32_t ParticleFrameOf(const ParticleEmitterDefinition& emitter, std::uint32_t seed)
{
    const std::uint32_t frames = emitter.StartFrameMax - emitter.StartFrameMin + 1;
    if (frames == 1)
        return emitter.StartFrameMin;
    const auto pick = static_cast<std::uint32_t>(ParticleUnit(seed, ParticleDraw::Frame) * static_cast<float>(frames));
    return emitter.StartFrameMin + std::min(pick, frames - 1);
}

[[nodiscard]] inline ParticleAppearance ParticleAppearanceAt(const ParticleEmitterDefinition& emitter,
                                                             std::uint32_t seed, float turning, float life)
{
    return { .HalfSize = ParticleHalfSize(emitter, seed, life),
             .Rotation = ParticleTurnAt(emitter, seed, turning),
             .Frame = ParticleFrameOf(emitter, seed) };
}
