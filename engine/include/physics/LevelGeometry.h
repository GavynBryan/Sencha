#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class PhysicsQueries;
class World;
struct RaycastHit;

// Whether what a query struck is the level: a body that never moves, or one no entity
// owns, and nothing that can be hurt.
[[nodiscard]] bool StruckLevel(const World& world, const RaycastHit& hit);

// Whether a shot along `direction` that misses a target `distance` away goes on to strike
// the level within `reach` of where it was fired. Characters do not stop it.
[[nodiscard]] bool LevelBacksShot(const World& world, const PhysicsQueries& physics, EntityId shooter,
                                  const Vec3d& from, const Vec3d& direction, float distance, float reach);
