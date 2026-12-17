#include <particles/ParticleBounds.h>

#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/Transform3d.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleRuntime.h>

#include <algorithm>
#include <numbers>

namespace
{
// Turbulence keeps each axis within twice its strength of the particle's path.
constexpr float kWanderPerStrength = 2.0f * std::numbers::sqrt3_v<float>;

Vec3d PullOf(const ParticleEmitterDefinition& definition, const Gravity& gravity, const Vec3d& wind)
{
    return ParticlePullOf(ParticleAccelerationUnder(definition, gravity), wind, definition.Drag * definition.WindResponse);
}
} // namespace

Vec3d ParticleAccelerationUnder(const ParticleEmitterDefinition& definition, const Gravity& gravity)
{
    return definition.Acceleration + gravity.Acceleration() * definition.GravityScale;
}

Vec3d ParticlePullTurned(const ParticleEmitterDefinition& definition, const Gravity& gravity, const Vec3d& wind,
                         const Quatf& toStored)
{
    return toStored.RotateVector(PullOf(definition, gravity, wind));
}

Aabb3d ParticleDrawnBounds(const ParticleEmitterDefinition& definition, const ParticleEmitterState& state,
                           const ParticleEmitterFrame* local)
{
    if (state.Count == 0 || !state.Bounds.IsValid())
        return Aabb3d::Empty();
    const Vec3d reach(definition.MaxReach, definition.MaxReach, definition.MaxReach);
    Aabb3d stored = state.Bounds;
    if (local != nullptr)
        stored = TransformAabb(stored, Transform3f(local->Origin, local->Rotation, Vec3d::One()).ToMat4());
    return Aabb3d(stored.Min - reach, stored.Max + reach);
}

Aabb3d ParticleDrawnBounds(const ParticleEmitterView& view)
{
    Aabb3d drawn = ParticleDrawnBounds(view.Definition, view.State, view.Local);
    if (view.Head != nullptr && drawn.IsValid())
    {
        const Vec3d reach(view.Definition.MaxReach, view.Definition.MaxReach, view.Definition.MaxReach);
        drawn.ExpandToInclude(*view.Head - reach);
        drawn.ExpandToInclude(*view.Head + reach);
    }
    return drawn;
}

float ParticleTravelBound(const ParticleEmitterDefinition& definition, const Gravity& gravity, const Vec3d& wind)
{
    const Vec3d pull = PullOf(definition, gravity, wind);
    const ParticleMotionStep life = ParticleMotionOver(definition.Drag, definition.Lifetime.Max);
    const float offset = definition.Shape == ParticleSpawnShape::Sphere ? definition.Radius : 0.0f;
    return offset + definition.Speed.Max * life.VelocityGain + pull.Magnitude() * life.AccelerationGain
         + definition.Turbulence * kWanderPerStrength;
}

float ParticleStepReach(const ParticleEmitterDefinition& definition, float fastest, const Gravity& gravity,
                        const Vec3d& wind, float seconds)
{
    // Under drag nothing outruns the faster of its start and its terminal speed;
    // without it, a particle gains its pull over at most its life.
    const float pull = PullOf(definition, gravity, wind).Magnitude();
    const float speed = definition.Drag > 0.0f ? std::max(fastest, pull / definition.Drag)
                                               : fastest + pull * definition.Lifetime.Max;
    // A wander's change is at most twice the wander itself.
    return speed * seconds + 2.0f * definition.Turbulence * kWanderPerStrength;
}
