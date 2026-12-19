#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class PhysicsQueries;
class World;
struct CameraComponent;

// How far from a surface a camera's eye must be for its near plane to lie wholly on the eye's
// side, pitched any way: about 14 cm for the default camera.
[[nodiscard]] float SurfaceClearanceOf(const CameraComponent& camera);

// Whether an eye placed `height` above a surface is shown above it. It changes sides only once it
// is past the surface by `clearance`, so an eye that bobs there stays where it is.
[[nodiscard]] bool IsShownAbove(float height, float clearance, bool wasAbove);

// Keeps `camera`'s presented eye clear of the surface of the fluid at `eye`, through its
// CameraClearance, so no picture is half in and half out. A camera policy calls it each frame with
// where it places the eye and the point it watches: the eye goes under only once both are, so one
// on a boom stays above a body that is. A first-person eye is its own subject.
// Adds the component on first use: structural then, so outside any query.
void KeepEyeClearOfFluid(World& world, const PhysicsQueries& queries, EntityId camera, const Vec3d& eye,
                         const Vec3d& subject);
