#include <render/FluidImpulses.h>

#include <algorithm>
#include <numbers>

namespace
{
// Metres: some seven texels of a FluidRippleMap. The waves' steps wear a shorter one away.
constexpr float kShortestWave = 0.45f;
// The slope of the hardest dip's side. The waves that leave it are a fraction as steep; the slope one
// breaks into foam at is BREAKS_FROM and BREAKS_BY in sencha_fluid_surface.frag.glsl.
constexpr float kSteepest = 2.5f;

// Metres from crest to crest: longer the wider what made it, and the harder it went in.
float WaveOf(const FluidImpulse& impulse)
{
    return std::max(kShortestWave, 0.3f + 1.6f * impulse.Radius + 0.6f * impulse.Strength);
}
} // namespace

void FluidImpulses::Add(const FluidImpulse& impulse)
{
    std::erase_if(Latest, [&](const FluidImpulse& kept) { return kept.At < impulse.At - kKeptSeconds; });
    if (Latest.size() < kCapacity)
    {
        Latest.push_back(impulse);
        return;
    }
    const auto weakest = std::ranges::min_element(Latest, {}, &FluidImpulse::Strength);
    if (weakest->Strength < impulse.Strength)
        *weakest = impulse;
}

FluidDip DipOf(const FluidImpulse& impulse)
{
    const float wave = WaveOf(impulse);
    return { .Radius = wave / std::numbers::pi_v<float>,
             .Depth = kSteepest * impulse.Strength * wave / (2.0f * std::numbers::pi_v<float>) };
}
