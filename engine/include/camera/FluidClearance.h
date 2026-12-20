#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class PhysicsQueries;
class World;

// Keeps `camera`'s presented eye to one side of a fluid's surface that is near `eye`, under it only
// once `eye` and `subject`, the point it watches, both are. Called each frame by a camera policy.
// Structural on first use, so outside any query. docs/gameplay/camera.md.
void KeepEyeClearOfFluid(World& world, const PhysicsQueries& queries, EntityId camera, const Vec3d& eye,
                         const Vec3d& subject);
