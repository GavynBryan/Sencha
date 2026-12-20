#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <span>
#include <vector>

// One push on a fluid's surface, which its waves start from
// (docs/physics/fluid-volumes.md, "What it shows of what moves in it").
struct FluidImpulse
{
    // On the surface.
    Vec3d Centre = Vec3d::Zero();
    // Of what made it: a wide thing makes long waves.
    float Radius = 0.0f;
    // From 0 to 1.
    float Strength = 0.0f;
    // In the simulation's seconds, which a camera's TimeSeconds is in too.
    double At = 0.0;
};

// A World resource of a machine that presents: the latest pushes, which the waves' next steps take up.
// Never replicated or saved.
class FluidImpulses
{
public:
    // Past this the weakest of them goes.
    static constexpr std::size_t kCapacity = 64;
    // Longer than a frame, so that each is still here when a frame comes to it.
    static constexpr double kKeptSeconds = 0.5;

    void Add(const FluidImpulse& impulse);
    [[nodiscard]] std::span<const FluidImpulse> All() const { return Latest; }

private:
    std::vector<FluidImpulse> Latest;
};

// The dip an impulse presses into the surface, and the rim that what it pushed aside makes around it.
struct FluidDip
{
    // Metres: from the middle to where the dip turns into the rim, and its depth in the middle.
    float Radius = 0.0f;
    float Depth = 0.0f;
};

[[nodiscard]] FluidDip DipOf(const FluidImpulse& impulse);
