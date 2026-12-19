#include <camera/CameraClearance.h>

#include <components/CameraComponent.h>

#include <algorithm>
#include <cmath>

namespace
{
// Covers what a tilt rolls a corner of the near plane out by.
constexpr float kMarginMeters = 0.02f;
} // namespace

float NearPlaneClearance(const CameraComponent& camera, float fovYRadians)
{
    const float halfHeight = camera.Projection == ProjectionKind::Perspective
        ? camera.NearPlane * std::tan(fovYRadians * 0.5f)
        : camera.OrthographicHeight * 0.5f;
    return std::hypot(camera.NearPlane, halfHeight) + kMarginMeters;
}

Vec3d HoldClear(const CameraClearance& clearance, float distance, const Vec3d& eye)
{
    if (!clearance.Held)
        return eye;
    const float missing = distance - clearance.Boundary.SignedDistanceTo(eye);
    return eye + clearance.Boundary.Normal * std::max(0.0f, missing);
}
