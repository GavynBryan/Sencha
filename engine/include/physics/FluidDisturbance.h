#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Plane.h>

#include <optional>

// Something that may meet a fluid's surface, as one tick moved it.
struct FluidMover
{
    Vec3d From = Vec3d::Zero();
    Vec3d To = Vec3d::Zero();
    // From its centre to its highest and lowest points.
    float HalfHeight = 0.0f;
    // Of the hole it makes in the surface.
    float Radius = 0.0f;
    // Kilograms.
    float Mass = 0.0f;
    // Metres per second it stirs the fluid at while it stays where it is, as one treading water does.
    float Stir = 0.0f;
};

struct FluidDisturbance
{
    // On the surface.
    Vec3d Point = Vec3d::Zero();
    // From 0 to 1.
    float Strength = 0.0f;
    // Its top or its bottom went through the surface; otherwise it is moving about in it.
    bool Crossed = false;
};

// A sphere of water's, for a thing whose mass nothing says.
[[nodiscard]] float FluidMassDisplaced(float radius);

// What `mover` does to `surface` in a tick of `seconds`, harder the heavier and the faster it is;
// nothing when none of it is there.
[[nodiscard]] std::optional<FluidDisturbance> DisturbanceOf(const Plane& surface, const FluidMover& mover,
                                                            float seconds);
