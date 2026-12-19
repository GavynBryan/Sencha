#include <render/FluidRipples.h>

#include <math/geometry/3d/Frustum.h>
#include <math/geometry/3d/Sphere.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kGravity = 9.81f;
// The slope of the hardest ring as it starts.
constexpr float kSteepest = 1.2f;
constexpr float kShortestWave = 0.2f;
constexpr float kWavesAcross = 1.5f;

// Seconds it takes to die away.
float LifetimeOf(const FluidRipple& ripple)
{
    return 1.0f + 2.0f * ripple.Strength;
}

float AgeOf(const FluidRipple& ripple, double seconds)
{
    return static_cast<float>(std::max(0.0, seconds - ripple.StartedAt));
}
} // namespace

float StrengthLeft(const FluidRipple& ripple, double seconds)
{
    return ripple.Strength * std::max(0.0f, 1.0f - AgeOf(ripple, seconds) / LifetimeOf(ripple));
}

void FluidRipples::Add(const FluidRipple& ripple, double seconds)
{
    const auto left = [seconds](const FluidRipple& ring) { return StrengthLeft(ring, seconds); };
    std::erase_if(Rings, [&](const FluidRipple& ring) { return left(ring) <= 0.0f; });
    if (Rings.size() < kCapacity)
    {
        Rings.push_back(ripple);
        return;
    }
    const auto weakest = std::ranges::min_element(Rings, {}, left);
    if (left(*weakest) < left(ripple))
        *weakest = ripple;
}

GpuFluidRipple RingAt(const FluidRipple& ripple, double seconds)
{
    // Longer the wider what made it, and the harder it went in.
    const float wave = kShortestWave + ripple.Radius + 0.3f * ripple.Strength;
    // Waves on deep water go as fast as they are long.
    const float speed = std::sqrt(kGravity * wave / kTwoPi);
    const float travelled = speed * AgeOf(ripple, seconds);
    const float front = ripple.Radius + travelled;
    // Spread over a longer ring, it is lower.
    const float slope = kSteepest * StrengthLeft(ripple, seconds) * std::sqrt(wave / (wave + travelled));
    return { .CentreFront = Vec4(ripple.Centre.X, ripple.Centre.Y, ripple.Centre.Z, front),
             .Wave = Vec4(slope, kTwoPi / wave, kWavesAcross * wave, 0.0f) };
}

FluidRippleSet RipplesInView(std::span<const FluidRipple> ripples, const Vec3d& eye, const Frustum& view,
                             double seconds)
{
    std::vector<std::pair<float, GpuFluidRipple>> seen;
    seen.reserve(ripples.size());
    for (const FluidRipple& ripple : ripples)
    {
        const GpuFluidRipple ring = RingAt(ripple, seconds);
        const float outer = ring.CentreFront.W + ring.Wave.Z;
        if (ring.Wave.X <= 0.0f || !view.IntersectsSphere(Sphere{ ripple.Centre, outer }))
            continue;
        const float away = std::max((ripple.Centre - eye).Magnitude(), outer);
        seen.emplace_back(ring.Wave.X * outer / away, ring);
    }
    FluidRippleSet shown;
    shown.Count = static_cast<std::uint32_t>(std::min(seen.size(), shown.Rings.size()));
    std::ranges::partial_sort(seen, seen.begin() + shown.Count, std::greater{}, &std::pair<float, GpuFluidRipple>::first);
    for (std::uint32_t index = 0; index < shown.Count; ++index)
        shown.Rings[index] = seen[index].second;
    return shown;
}
