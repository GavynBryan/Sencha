#include "ListenerPan.h"

#include <algorithm>

float ListenerPan(const Transform3f& listener, const Vec3d& position)
{
    constexpr float kWidestPan = 0.8f;
    // Nearer than this a sound moves to the middle, so walking through it does not flip sides.
    constexpr float kCentringMetres = 1.0f;

    const Vec3d offset = position - listener.Position;
    const float toTheRight = listener.Right().Dot(offset);
    return kWidestPan * toTheRight / std::max(offset.Magnitude(), kCentringMetres);
}
