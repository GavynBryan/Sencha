#pragma once

#include <projectile/Projectile.h>
#include <projectile/ProjectileMuzzle.h>
#include <projectile/ProjectileState.h>
#include <world/ComponentRegistrar.h>

// A projectile prefab's authored definition, the flight every machine knows of,
// the authority's working state while it flies, and where this machine draws it from.
using ProjectileComponents = ComponentSet<Projectile, ProjectileFlight, ProjectileMotion, ProjectileMuzzle>;

inline void RegisterProjectileComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<ProjectileComponents>();
}

void RegisterProjectileRelocation(World& world);
