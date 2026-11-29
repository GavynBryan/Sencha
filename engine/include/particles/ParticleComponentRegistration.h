#pragma once

#include <particles/ParticleEmitterComponent.h>
#include <world/ComponentRegistrar.h>

// Placed particle effects. Authored and never replicated: each presenting
// machine plays what the content it loaded places.
using ParticleComponents = ComponentSet<ParticleEmitterComponent>;

inline void RegisterParticleComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<ParticleComponents>();
}
