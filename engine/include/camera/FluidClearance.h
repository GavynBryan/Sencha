#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class PhysicsQueries;
class World;

// Whether an eye placed `height` above a surface is shown above it. It changes sides only once it
// is past the surface by `clearance`, so an eye that bobs there stays where it is.
[[nodiscard]] bool IsShownAbove(float height, float clearance, bool wasAbove);

// Keeps `camera`'s presented eye to one side of the surface of the fluid at `eye`, under it only
// once `eye` and `subject`, the point it watches, both are. Called each frame by a camera policy.
// Structural on first use, so outside any query. docs/gameplay/camera.md.
void KeepEyeClearOfFluid(World& world, const PhysicsQueries& queries, EntityId camera, const Vec3d& eye,
                         const Vec3d& subject);
