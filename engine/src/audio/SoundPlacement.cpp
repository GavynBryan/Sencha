#include "SoundPlacement.h"

#include "VoiceScheduler.h"

#include <algorithm>
#include <cmath>

namespace
{
// The cutoff at which the mixer's filter, 12 dB an octave, leaves `share` of a sound's highs.
float LowPassLeaving(float share)
{
    if (share >= 1.0f)
        return kUnfilteredHz;
    return std::min(kUnfilteredHz, kHighsHz / std::pow(1.0f / (share * share) - 1.0f, 0.25f));
}
} // namespace

SoundObstruction SoundObstruction::BlendedWith(const SoundObstruction& other, float share) const
{
    return { .GainShare = std::lerp(GainShare, other.GainShare, share),
             .HighShare = std::lerp(HighShare, other.HighShare, share),
             .Astray = Vec3d::Lerp(Astray, other.Astray, share),
             .MetresNearer = std::lerp(MetresNearer, other.MetresNearer, share) };
}

SoundObstruction ObstructionOf(std::span<const AcousticArrival> arrivals, const Vec3d& ear,
                               const DistanceFalloff& falloff)
{
    const AcousticRoute& straight = arrivals.front().Route;
    const float nearest = NearestRoute(arrivals).Metres;
    const float clear = ClearGainAt(falloff, nearest);
    if (clear <= 0.0f)
        return {};
    const AcousticMix mix = MixArrivals(arrivals, ear, [&](float metres) { return ClearGainAt(falloff, metres); });
    return { .GainShare = mix.Gain / clear,
             .HighShare = mix.HighGain / clear,
             .Astray = mix.Toward - DirectionHeard(straight.FirstPoint - ear),
             .MetresNearer = straight.Metres - nearest };
}

float ClearGainAt(const DistanceFalloff& falloff, float metres)
{
    // Squared: a straight line sounds nearly as loud for most of the way, and then drops.
    const float strength = falloff.StrengthAt(metres);
    return strength * strength;
}

SoundPlacement PlaceSound(const Transform3f& listener, const Vec3d& position, const DistanceFalloff& falloff,
                          const SoundObstruction& obstruction)
{
    // Below 1, so the far ear always gets something.
    constexpr float kWidestPan = 0.8f;

    const Vec3d offset = position - listener.Position;
    const float metres = std::max(offset.Magnitude() - obstruction.MetresNearer, 0.0f);
    const float strength = falloff.StrengthAt(metres);
    const float gain = ClearGainAt(falloff, metres) * obstruction.GainShare;
    // What a room gives back is nearly as loud anywhere in it.
    const float roomShare = strength * obstruction.GainShare;
    if (std::max(gain, roomShare) < kQuietestHeard)
        return {};
    return { .Gain = gain < kQuietestHeard ? 0.0f : gain,
             .Pan = kWidestPan * listener.Right().Dot(DirectionHeard(offset) + obstruction.Astray),
             .LowPassHz = LowPassLeaving(obstruction.HighShare / obstruction.GainShare),
             .RoomShare = roomShare };
}
