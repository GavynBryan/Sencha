#include <render/ReflectionFaceCamera.h>

#include <math/Angle.h>
#include <render/CameraProjection.h>
#include <render/LightGpuTypes.h>
#include <render/ReflectedContent.h>

#include <array>
#include <cassert>

namespace
{
constexpr float kNearPlane = 0.05f;

struct FaceDirections
{
    Vec3d Forward;
    Vec3d Up;
};

const std::array<FaceDirections, kReflectionCubeFaces> kFaces{ {
    { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 1.0f, 0.0f) },
    { Vec3d(-1.0f, 0.0f, 0.0f), Vec3d(0.0f, 1.0f, 0.0f) },
    { Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, 0.0f, -1.0f) },
    { Vec3d(0.0f, -1.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) },
    { Vec3d(0.0f, 0.0f, 1.0f), Vec3d(0.0f, 1.0f, 0.0f) },
    { Vec3d(0.0f, 0.0f, -1.0f), Vec3d(0.0f, 1.0f, 0.0f) },
} };
} // namespace

CameraRenderData ReflectionFaceCamera(const Vec3d& point, std::uint32_t face)
{
    assert(face < kReflectionCubeFaces);
    const FaceDirections& directions = kFaces[face];
    CameraRenderData camera;
    camera.View = Mat4::MakeLookAt(point, point + directions.Forward, directions.Up);
    camera.Projection = MakeVulkanPerspective(ToRadians(90.0f), 1.0f, kNearPlane, kReflectionReach);
    camera.ViewProjection = camera.Projection * camera.View;
    camera.Position = point;
    camera.ViewFrustum = Frustum::FromViewProjection(camera.ViewProjection);
    return camera;
}
