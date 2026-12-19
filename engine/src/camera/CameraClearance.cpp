#include <camera/CameraClearance.h>

#include <components/CameraComponent.h>

#include <algorithm>
#include <cmath>

namespace
{
// Keeps rounding from drawing the surface through the near plane.
constexpr float kMarginMeters = 0.005f;
} // namespace

float NearPlaneReach(const CameraComponent& camera, float fovYRadians, float aspect, const Quatf& turn,
                     const Vec3d& towards)
{
    const float halfHeight = camera.Projection == ProjectionKind::Perspective
        ? camera.NearPlane * std::tan(fovYRadians * 0.5f)
        : camera.OrthographicHeight * 0.5f;
    return camera.NearPlane * std::abs(turn.RotateVector(Vec3d::Forward()).Dot(towards))
        + halfHeight * std::abs(turn.RotateVector(Vec3d::Up()).Dot(towards))
        + halfHeight * aspect * std::abs(turn.RotateVector(Vec3d::Right()).Dot(towards)) + kMarginMeters;
}

Vec3d HoldClear(const CameraClearance& clearance, float distance, const Vec3d& eye)
{
    if (!clearance.Held)
        return eye;
    const float missing = distance - clearance.Boundary.SignedDistanceTo(eye);
    return eye + clearance.Boundary.Normal * std::max(0.0f, missing);
}
