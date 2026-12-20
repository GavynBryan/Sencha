#include <movement/SteerAlong.h>

#include <math/geometry/3d/ClampedToLength.h>
#include <movement/MovementIntent.h>

#include <cmath>

void SteerAlong(MovementIntent& intent, const AimAngles& aim, const Vec2d& move)
{
    const Quatf heading = Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw);
    const Vec3d pushed = heading.RotateVector(Vec3d::Right() * move.X + Vec3d::Forward() * move.Y);
    const float length = pushed.Magnitude();
    intent.WishDir = ClampedToLength(pushed, 1.0f);
    intent.WishRise = length > 0.0f ? move.Y / length * std::sin(aim.Pitch) : 0.0f;
}
