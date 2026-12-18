#include "ProjectedDepth.h"

#include <gtest/gtest.h>

#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <math/Angle.h>
#include <math/ClipDepth.h>
#include <render/CameraProjection.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewFrame.h>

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

// What engine/shaders/linked_view_surface.vert.glsl draws, for a float depth format.
Vec4 ClipOfSurface(const CameraRenderData& camera, const Vec3d& world)
{
    Vec4 clip = ClipFromEye(camera, world);
    clip.Z += LinkedViewSurfaceDepthBias::ArithmeticTermsFraction * ClipDepthTermsSize(camera, world);
    return clip;
}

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

// A wall's face turned and tilted about a corner a brush has in its own space, with an opening
// flat on it, `distance` from the origin along X and Z.
struct TiltedWall
{
    Mat4 World;
    ApertureFrame Opening;

    TiltedWall(float distance, float yaw, float pitch)
    {
        const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), yaw) * Quatf::FromAxisAngle(Vec3d::Right(), pitch);
        const Transform3f placed(Vec3d{ distance + 0.37f, 1.3f, -distance - 0.83f }, turn, Vec3d::One());
        World = placed.ToMat4();
        Opening.Origin = placed.TransformPoint(Vec3d{ 3.1f, 2.7f, 0.0f });
        Opening.Normal = turn.RotateVector(Vec3d{ 0.0f, 0.0f, 1.0f });
        Opening.Right = turn.RotateVector(Vec3d::Right());
        Opening.Up = turn.RotateVector(Vec3d::Up());
        Opening.HalfExtents = Vec2d{ 1.0f, 1.3f };
    }

    // The half of the face that holds the opening's lower right half.
    [[nodiscard]] Triangle Face() const
    {
        const auto corner = [&](float x, float y) {
            const Vec4 world = World * Vec4{ x, y, 0.0f, 1.0f };
            return Vec3d{ world.X, world.Y, world.Z };
        };
        return { corner(-4.9f, -5.3f), corner(11.1f, -5.3f), corner(11.1f, 10.7f) };
    }
};

Triangle LowerRightHalf(const Vec3d& origin, const Vec3d& right, const Vec3d& up)
{
    return { origin - right - up, origin + right - up, origin + right + up };
}

Triangle LowerRightHalf(const LinkedViewSurfaceInstance& surface)
{
    const auto vector = [](const float (&v)[3]) { return Vec3d{ v[0], v[1], v[2] }; };
    return LowerRightHalf(vector(surface.Origin), vector(surface.Right), vector(surface.Up));
}

// Whether `surface` is drawn over `wall` at the middle of its lower right half, by what the
// vertex shader gives it alone: the rasterizer's slope term is left out.
bool DrawsOver(const CameraRenderData& camera, const Triangle& surface, const Triangle& wall)
{
    const Vec4 middle = ClipFromEye(camera, (surface[0] + surface[1] + surface[2]) * (1.0f / 3.0f));
    const Vec2d ndc{ middle.X / middle.W, middle.Y / middle.W };
    return IsNearerDepth(static_cast<float>(At(camera, surface, ndc, ClipOfSurface)),
                         static_cast<float>(At(camera, wall, ndc, ClipFromEye)));
}

struct ViewsLost
{
    int Lifted = 0;
    int Flat = 0;
};

// Over how many views a tilted wall `distance` from the origin draws over the surface on it, as
// MakeLinkedViewSurface lifts it and flat in its plane.
ViewsLost TiltedWallDrawsOver(float distance)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    ViewsLost lost;
    for (int turn = 0; turn < 24; ++turn)
        for (const float pitch : { -0.71f, -0.23f, 0.31f, 0.87f })
            for (const float away : { 0.3f, 0.7f, 1.5f, 4.0f, 11.0f, 40.0f, 150.0f, 600.0f })
            {
                const TiltedWall wall(distance, 0.07f + 0.2618f * static_cast<float>(turn), pitch);
                const ApertureFrame& opening = wall.Opening;
                const Vec3d eye = opening.Origin + opening.Normal * away + opening.Right * (0.4f * away);
                const CameraRenderData camera = LookingAt(projection, eye, opening.Origin);
                const Triangle face = wall.Face();
                const Triangle flat = LowerRightHalf(opening.Origin, opening.Right * opening.HalfExtents.X,
                                                     opening.Up * opening.HalfExtents.Y);
                lost.Lifted += DrawsOver(camera, LowerRightHalf(MakeLinkedViewSurface(opening, camera, {})), face) ? 0 : 1;
                lost.Flat += DrawsOver(camera, flat, face) ? 0 : 1;
            }
    return lost;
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
    const double tieMargin = std::ldexp(LinkedViewSurfaceDepthBias::ArithmeticTermsFraction, 24);

    for (const float distance : { 0.0f, 50.0f, 212.0f, 1000.0f })
        EXPECT_LT(WorstCoplanarDepthError(distance, ClipFromEye), kEyeRelativeSteps) << distance << " m";
    for (const float distance : { 212.0f, 1000.0f })
        EXPECT_GT(WorstCoplanarDepthError(distance, ClipFromWorld), tieMargin) << distance << " m";
}

TEST(LinkedViewSurface, DrawsOverATiltedWallItLiesFlatOnKilometresFromTheOrigin)
{
    for (const float distance : { 0.0f, 212.0f, 1000.0f, 4000.0f })
        EXPECT_EQ(TiltedWallDrawsOver(distance).Lifted, 0) << distance << " m";
    for (const float distance : { 1000.0f, 4000.0f })
        EXPECT_GT(TiltedWallDrawsOver(distance).Flat, 0) << distance << " m";
}

// The wall's far corners round at their own distance from the eye, not at the surface's, and a
// linked view's tilted near plane rounds its depths more than the main view's.
TEST(LinkedViewSurface, DrawsOverAWallThatReachesFarPastIt)
{
    const Mat4 mainView = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    const Vec3d exitNormal = Vec3d{ 0.5f, 0.0f, -1.0f }.Normalized();
    const Mat4 linkedView = MakeObliqueProjection(mainView, Vec4{ exitNormal.X, exitNormal.Y, exitNormal.Z, -0.3f });
    const ApertureFrame opening = MakeApertureFrame(
        Transform3f{ Vec3d{ 7.0f, 1.5f, 0.0f }, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)), Vec3d::One() },
        Vec2d{ 1.0f, 1.5f });
    const Triangle wall{ Vec3d{ -180.0f, -3.0f, 0.0f }, Vec3d{ 190.0f, -3.0f, 0.0f }, Vec3d{ 190.0f, 160.0f, 0.0f } };
    for (const Mat4& projection : { mainView, linkedView })
        for (const float away : { 0.6f, 1.0f, 1.7f, 3.0f, 9.0f, 45.0f, 300.0f, 900.0f })
        {
            int lost = 0;
            for (int step = 0; step < 200; ++step)
            {
                const Vec3d aside = Vec3d{ 1.0f, 0.31f, 0.0f } * (away * (0.0071f * static_cast<float>(step) - 0.7f));
                const Vec3d eye = opening.Origin + opening.Normal * away + aside;
                const CameraRenderData camera = LookingAt(projection, eye, opening.Origin + aside * 0.4f);
                lost += DrawsOver(camera, LowerRightHalf(MakeLinkedViewSurface(opening, camera, {})), wall) ? 0 : 1;
            }
            EXPECT_EQ(lost, 0) << away << " m away, " << (projection == mainView ? "main" : "linked") << " view";
        }
}
