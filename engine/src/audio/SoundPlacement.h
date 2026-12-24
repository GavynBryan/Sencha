#pragma once

#include <audio/LowPass.h>
#include <math/DistanceFalloff.h>
#include <math/geometry/3d/Transform3d.h>
#include <spatial/acoustic/AcousticQuery.h>

#include <span>

// How a sound at a place reaches a listener.
struct SoundPlacement
{
    float Gain = 0.0f;
    float Pan = 0.0f; // -1 left, 0 ahead, behind or overhead, 1 right
    float LowPassHz = kUnfilteredHz;
    float RoomShare = 0.0f; // how loud the room hears it, which falls more slowly than Gain
};

// What stands in the way of a sound does to it.
struct SoundObstruction
{
    float GainShare = 1.0f; // left of what it would be with nothing in the way
    float HighShare = 1.0f; // the same of its highs
    Vec3d Astray = Vec3d::Zero(); // from the way it lies to the way it seems to come from
    float MetresNearer = 0.0f; // than the straight line, by a world link

    // `share` of the way from this to `other`.
    [[nodiscard]] SoundObstruction BlendedWith(const SoundObstruction& other, float share) const;
};

[[nodiscard]] SoundObstruction ObstructionOf(std::span<const AcousticArrival> arrivals, const Vec3d& ear,
                                             const DistanceFalloff& falloff);

// How loud a sound is `metres` away with nothing in the way.
[[nodiscard]] float ClearGainAt(const DistanceFalloff& falloff, float metres);

[[nodiscard]] SoundPlacement PlaceSound(const Transform3f& listener, const Vec3d& position,
                                        const DistanceFalloff& falloff, const SoundObstruction& obstruction = {});
