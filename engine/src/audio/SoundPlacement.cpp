#include "SoundPlacement.h"

#include <algorithm>

SoundPlacement PlaceSound(const Transform3f& listener, const Vec3d& position, const DistanceFalloff& falloff)
{
    // Short of either end, so no sound leaves one ear with nothing.
    constexpr float kWidestPan = 0.8f;
    // Nearer than this a sound moves to the middle, so walking through it does not flip sides.
    constexpr float kCentringMetres = 1.0f;

    const Vec3d offset = position - listener.Position;
    const float distance = offset.Magnitude();
    const float strength = falloff.StrengthAt(distance);
    // Squared, because loudness is heard in ratios: a straight line stays loud and then drops.
    return { .Gain = strength * strength,
             .Pan = kWidestPan * listener.Right().Dot(offset) / std::max(distance, kCentringMetres) };
}
