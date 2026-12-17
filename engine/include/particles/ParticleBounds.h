#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

struct ParticleEmitterDefinition;
struct ParticleEmitterFrame;
struct ParticleEmitterState;
struct ParticleEmitterView;
struct Gravity;

// What an emitter draws covers in world space: its particles' box grown by its
// MaxReach, carried through `local`'s frame for local space; a view's adds a
// ribbon's head.
[[nodiscard]] Aabb3d ParticleDrawnBounds(const ParticleEmitterDefinition& definition, const ParticleEmitterState& state,
                                         const ParticleEmitterFrame* local);
[[nodiscard]] Aabb3d ParticleDrawnBounds(const ParticleEmitterView& view);

// The emitter's own acceleration with its share of gravity.
[[nodiscard]] Vec3d ParticleAccelerationUnder(const ParticleEmitterDefinition& definition, const Gravity& gravity);

// That acceleration and the wind's pull on a particle under `wind` (m/s), turned by `toStored` into a
// local-space instance's stored space. Out of line, so the serial step and a worker's move
// take the same bits (docs/particles/runtime.md, "Workers").
[[nodiscard]] Vec3d ParticlePullTurned(const ParticleEmitterDefinition& definition, const Gravity& gravity,
                                       const Vec3d& wind, const Quatf& toStored);

// The farthest, in metres, a particle can get from where it spawns over its life
// under `wind` (m/s), velocity inherited from its emitter aside
// (docs/particles/runtime.md, "Level of detail").
[[nodiscard]] float ParticleTravelBound(const ParticleEmitterDefinition& definition, const Gravity& gravity,
                                        const Vec3d& wind);

// The farthest, in metres, a particle no faster than `fastest` m/s moves in
// `seconds` under `wind`, wander included: what bounds the test of an emitter
// against the apertures (docs/particles/runtime.md, "Through a link").
[[nodiscard]] float ParticleStepReach(const ParticleEmitterDefinition& definition, float fastest,
                                      const Gravity& gravity, const Vec3d& wind, float seconds);
