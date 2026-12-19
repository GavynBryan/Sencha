#pragma once

#include <math/Vec.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

struct Frustum;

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

// The std140 twin of GpuFluidRipple in mesh_view.glsli.
struct GpuFluidRipple
{
    // World centre, then how far out the ring has got.
    Vec4 CentreFront;
    // Its steepest slope, radians a metre, half its width, and one unused.
    Vec4 Wave;
};
static_assert(sizeof(GpuFluidRipple) == 32);

// The most rings one view draws: every fluid pixel tests each of them.
inline constexpr std::uint32_t kMaxViewFluidRipples = 16;

struct FluidRippleSet
{
    std::array<GpuFluidRipple, kMaxViewFluidRipples> Rings{};
    std::uint32_t Count = 0;
};

[[nodiscard]] GpuFluidRipple RingAt(const FluidRipple& ripple, double seconds);

// The rings a view from `eye` sees at `seconds`: where there are more than it draws, those that
// look largest.
[[nodiscard]] FluidRippleSet RipplesInView(std::span<const FluidRipple> ripples, const Vec3d& eye,
                                           const Frustum& view, double seconds);
