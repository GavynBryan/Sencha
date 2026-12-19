#include "ProjectedDepth.h"

#include <gtest/gtest.h>

#include <math/Angle.h>
#include <render/CameraProjection.h>

#include <algorithm>
#include <array>
#include <cmath>

using namespace ProjectedDepth;

namespace
{

// The world-space product the vertex shaders no longer take.
Vec4 ClipFromWorld(const CameraRenderData& camera, const Vec3d& world)
{
    return camera.ViewProjection * Vec4{ world.X, world.Y, world.Z, 1.0f };
}

using ClipFunction = Vec4 (*)(const CameraRenderData&, const Vec3d&);

struct CoplanarView
{
    Vec3d FromTarget;
    float NdcX;
    float NdcY;
};

// Eyes in front of a wall facing -X, and where on screen the two triangles are compared.
constexpr std::array kCoplanarViews{
    CoplanarView{ Vec3d{ -7.7f, 0.43f, 1.13f }, 0.0f, 0.0f },   CoplanarView{ Vec3d{ -2.9f, 0.61f, 3.47f }, 0.0f, 0.0f },
    CoplanarView{ Vec3d{ -1.83f, 0.37f, -0.71f }, 0.1f, 0.1f }, CoplanarView{ Vec3d{ -4.21f, -0.17f, -2.39f }, 0.0f, -0.1f },
    CoplanarView{ Vec3d{ -9.37f, 1.91f, 5.83f }, 0.0f, 0.0f },  CoplanarView{ Vec3d{ -3.14f, 0.29f, 0.53f }, -0.1f, 0.1f },
    CoplanarView{ Vec3d{ -5.59f, 2.27f, -6.61f }, 0.0f, 0.0f }, CoplanarView{ Vec3d{ -2.23f, 0.11f, 1.79f }, 0.1f, 0.0f },
};

// The most the depths of a large and a small triangle on one wall differ over kCoplanarViews,
// as a fraction of the terms clip z is summed from in steps of 2^-24, with the wall `distance`
// from the origin along X and Z.
double WorstCoplanarDepthError(float distance, ClipFunction clip)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    const Vec3d target{ distance, 1.3f, -distance };
    const auto onWall = [&](float y, float z) { return Vec3d{ distance, y, z - distance }; };
    const Triangle wall{ onWall(-0.5f, -8.0f), onWall(6.0f, -8.0f), onWall(6.0f, 8.0f) };
    const Triangle opening{ onWall(0.0f, -1.0f), onWall(2.6f, 1.0f), onWall(0.0f, 1.0f) };

    double worst = 0.0;
    for (const CoplanarView& view : kCoplanarViews)
    {
        const CameraRenderData camera = LookingAt(projection, target + view.FromTarget, target);
        const Vec2d ndc{ view.NdcX, view.NdcY };
        const double apart = std::abs(At(camera, wall, ndc, clip) - At(camera, opening, ndc, clip));
        worst = std::max(worst, apart * ClipFromEye(camera, target).W / ClipDepthTermsSize(camera, target));
    }
    return std::ldexp(worst, 24);
}

} // namespace

TEST(EyeRelativeViewProjection, GivesTheClipPositionTheViewProjectionGives)
{
    const Vec3d eye{ 3.7f, 1.6f, -2.3f };
    const Mat4 perspective = MakeVulkanPerspective(ToRadians(60.0f), 1.6f, 0.1f, 100.0f);
    Mat4 tiltedNear = perspective;
    tiltedNear[2][0] = 0.21f;
    tiltedNear[2][1] = -0.08f;
    tiltedNear[2][2] = -0.62f;
    tiltedNear[2][3] = -0.9f;

    for (const Mat4& projection : { perspective, tiltedNear, MakeVulkanOrthographic(-3.0f, 8.0f, -2.0f, 6.0f, 0.1f, 100.0f) })
    {
        const CameraRenderData camera = LookingAt(projection, eye, Vec3d{ -1.0f, 0.5f, -9.0f });
        for (const Vec3d& point : { eye, Vec3d{ -1.0f, 0.5f, -9.0f }, Vec3d{ 14.0f, -3.0f, 5.0f } })
        {
            const Vec4 expected = ClipFromWorld(camera, point);
            const Vec4 actual = ClipFromEye(camera, point);
            for (int i = 0; i < 4; ++i)
                EXPECT_NEAR(actual[i], expected[i], 1e-5f) << "component " << i;
        }
    }
}

TEST(EyeRelativeViewProjection, CoplanarTrianglesKeepOneDepthAtEveryDistanceFromTheOrigin)
{
    constexpr double kEyeRelativeSteps = 2.0;
    constexpr double kStepsFarApart = 64.0;

    for (const float distance : { 0.0f, 50.0f, 212.0f, 1000.0f })
        EXPECT_LT(WorstCoplanarDepthError(distance, ClipFromEye), kEyeRelativeSteps) << distance << " m";
    for (const float distance : { 212.0f, 1000.0f })
        EXPECT_GT(WorstCoplanarDepthError(distance, ClipFromWorld), kStepsFarApart) << distance << " m";
}
