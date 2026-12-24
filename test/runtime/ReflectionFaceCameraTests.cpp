#include <render/LightGpuTypes.h>
#include <render/ReflectedContent.h>
#include <render/ReflectionFaceCamera.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>

namespace
{
const Vec3d kPoint(3.0f, 2.0f, -5.0f);

struct CubeTexel
{
    std::uint32_t Face = 0;
    float U = 0.0f;
    float V = 0.0f;
};

// Where a cube map is read for `direction`: the "Cube Map Face Selection" table of the Vulkan specification.
CubeTexel ReadFor(const Vec3d& direction)
{
    const Vec3d size(std::abs(direction.X), std::abs(direction.Y), std::abs(direction.Z));
    const auto texel = [](std::uint32_t face, float s, float t, float major) {
        return CubeTexel{ face, (s / major + 1.0f) * 0.5f, (t / major + 1.0f) * 0.5f };
    };
    if (size.X >= size.Y && size.X >= size.Z)
        return direction.X > 0.0f ? texel(0, -direction.Z, -direction.Y, size.X)
                                  : texel(1, direction.Z, -direction.Y, size.X);
    if (size.Y >= size.Z)
        return direction.Y > 0.0f ? texel(2, direction.X, direction.Z, size.Y)
                                  : texel(3, direction.X, -direction.Z, size.Y);
    return direction.Z > 0.0f ? texel(4, direction.X, -direction.Y, size.Z)
                              : texel(5, -direction.X, -direction.Y, size.Z);
}
} // namespace

TEST(ReflectionFaceCamera, DrawsAPointWhereTheCubeIsReadForItOnceMirrored)
{
    const std::array<Vec3d, 8> directions{
        Vec3d(2.0f, 0.5f, 0.3f),  Vec3d(-2.0f, 0.5f, 0.3f), Vec3d(0.5f, 2.0f, 0.3f),  Vec3d(0.5f, -2.0f, 0.3f),
        Vec3d(0.5f, 0.3f, 2.0f),  Vec3d(0.5f, 0.3f, -2.0f), Vec3d(-1.0f, -3.0f, 2.0f), Vec3d(-1.0f, 2.0f, -3.0f),
    };
    for (const Vec3d& direction : directions)
    {
        const CubeTexel read = ReadFor(direction);
        const Vec3d seen = kPoint + direction;
        const CameraRenderData camera = ReflectionFaceCamera(kPoint, read.Face);
        const Vec4 clip = camera.ViewProjection * Vec4(seen.X, seen.Y, seen.Z, 1.0f);

        ASSERT_GT(clip.W, 0.0f) << "face " << read.Face;
        EXPECT_NEAR(1.0f - (clip.X / clip.W + 1.0f) * 0.5f, read.U, 1.0e-5f) << "face " << read.Face;
        EXPECT_NEAR((clip.Y / clip.W + 1.0f) * 0.5f, read.V, 1.0e-5f) << "face " << read.Face;
    }
}

TEST(ReflectionFaceCamera, SeesAsFarAsAPictureReaches)
{
    const CameraRenderData camera = ReflectionFaceCamera(kPoint, 0);
    const auto sees = [&](float metres) {
        return camera.ViewFrustum.IntersectsSphere(Sphere(kPoint + Vec3d(metres, 0.0f, 0.0f), 0.5f));
    };
    EXPECT_TRUE(sees(kReflectionReach - 1.0f));
    EXPECT_FALSE(sees(kReflectionReach + 1.0f));
}
