#include <math/geometry/3d/ThrowAngle.h>

#include <cassert>
#include <cmath>

ThrowAngle ThrowAngleTo(float level, float rise, float speed, float gravity)
{
    assert(speed > 0.0f);
    const float speedSquared = speed * speed;
    const float fall = gravity * level * level + 2.0f * rise * speedSquared;
    const float reach = speedSquared * speedSquared - gravity * fall;
    // The textbook root is the difference of two near equal numbers for a fast, flat throw; this form is not.
    const float pitch = reach >= 0.0f ? std::atan2(fall, level * (speedSquared + std::sqrt(reach)))
                                      : std::atan2(speedSquared, gravity * level);
    const float levelSpeed = speed * std::cos(pitch);
    const bool alongTheLevel = level > std::abs(rise) * 1.0e-3f && levelSpeed > 0.0f;
    return { .Pitch = pitch, .Seconds = alongTheLevel ? level / levelSpeed : std::abs(rise) / speed };
}
