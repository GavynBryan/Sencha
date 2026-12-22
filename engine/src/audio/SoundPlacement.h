#pragma once

#include <math/DistanceFalloff.h>
#include <math/geometry/3d/Transform3d.h>

// How a sound at a place reaches a listener.
struct SoundPlacement
{
    float Gain = 0.0f;
    float Pan = 0.0f; // -1 left, 0 ahead, behind or overhead, 1 right
};

[[nodiscard]] SoundPlacement PlaceSound(const Transform3f& listener, const Vec3d& position,
                                        const DistanceFalloff& falloff);
