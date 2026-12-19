#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class PhysicsQueries;
class World;

// Whether a body a query struck is the level: the world's static collision,
// something nothing moves or hurts. Level collision belongs to an entity of its own
// with a collider and nothing else, so having no entity does not identify it.
[[nodiscard]] bool IsLevelGeometry(const World& world, EntityId entity);

// Whether a shot along `direction` that misses a target `distance` away goes on to strike
// the level within `reach` of where it was fired. Characters do not stop it.
[[nodiscard]] bool LevelBacksShot(const World& world, const PhysicsQueries& physics, EntityId shooter,
                                  const Vec3d& from, const Vec3d& direction, float distance, float reach);
