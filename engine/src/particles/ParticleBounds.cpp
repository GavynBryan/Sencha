#include <particles/ParticleBounds.h>

#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/Transform3d.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleRuntime.h>

#include <numbers>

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

float ParticleTravelBound(const ParticleEmitterDefinition& definition, const Vec3d& wind)
{
    // Turbulence keeps each axis within twice its strength of the particle's path.
    constexpr float kWanderPerStrength = 2.0f * std::numbers::sqrt3_v<float>;
    const Vec3d pull = definition.Acceleration + wind * (definition.Drag * definition.WindResponse);
    const ParticleMotionStep life = ParticleMotionOver(definition.Drag, definition.Lifetime.Max);
    const float offset = definition.Shape == ParticleSpawnShape::Sphere ? definition.Radius : 0.0f;
    return offset + definition.Speed.Max * life.VelocityGain + pull.Magnitude() * life.AccelerationGain
         + definition.Turbulence * kWanderPerStrength;
}
