#include <render/FluidRipples.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
// The slope of the hardest ring as it starts. Where one this steep breaks into foam is
// BREAKS_FROM and BREAKS_BY in sencha_fluid_surface.frag.glsl.
constexpr float kSteepest = 1.2f;
// Metres: a few texels of a FluidRippleMap, which a shorter one would be lost between.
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

FluidRippleShape ShapeAt(const FluidRipple& ripple, double seconds, float gravity)
{
    // Longer the wider what made it, and the harder it went in.
    const float wave = kShortestWave + ripple.Radius + 0.3f * ripple.Strength;
    // Waves on deep water go as fast as they are long.
    const float speed = std::sqrt(gravity * wave / kTwoPi);
    const float travelled = speed * AgeOf(ripple, seconds);
    // Spread over a longer ring, it is lower.
    const float slope = kSteepest * StrengthLeft(ripple, seconds) * std::sqrt(wave / (wave + travelled));
    return { .Front = ripple.Radius + travelled,
             .HalfWidth = kWavesAcross * wave,
             .Slope = slope,
             .WaveNumber = kTwoPi / wave };
}
