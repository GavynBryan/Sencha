#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// A ring spreading over a fluid's surface from where something disturbed it
// (docs/physics/fluid-volumes.md, "What it shows of what moves in it").
struct FluidRipple
{
    // On the surface.
    Vec3d Centre = Vec3d::Zero();
    // Of what made it: a wide thing makes long, slow waves.
    float Radius = 0.0f;
    // From 0 to 1: how steep it starts and how long it lasts.
    float Strength = 0.0f;
    // In the simulation's seconds, which a camera's TimeSeconds is in too.
    double StartedAt = 0.0;
};

// A World resource of a machine that presents: the rings still spreading. Never replicated or saved.
class FluidRipples
{
public:
    // Past this the weakest of them goes.
    static constexpr std::size_t kCapacity = 64;

    // Drops the rings spent by `seconds`, then adds one.
    void Add(const FluidRipple& ripple, double seconds);
    [[nodiscard]] std::span<const FluidRipple> All() const { return Rings; }

private:
    std::vector<FluidRipple> Rings;
};

// How much of a ring's height is left at `seconds`: 0 once it is spent.
[[nodiscard]] float StrengthLeft(const FluidRipple& ripple, double seconds);

// A ring's wave at one moment, in metres and radians a metre.
struct FluidRippleShape
{
    // How far out it has got, and half its width.
    float Front = 0.0f;
    float HalfWidth = 0.0f;
    // The steepest it leans a surface.
    float Slope = 0.0f;
    float WaveNumber = 0.0f;

    [[nodiscard]] float Reach() const { return Front + HalfWidth; }
};

// Faster the harder the world pulls, at `gravity` metres per second squared.
[[nodiscard]] FluidRippleShape ShapeAt(const FluidRipple& ripple, double seconds, float gravity);
