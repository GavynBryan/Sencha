#include <gtest/gtest.h>

#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <math/Angle.h>
#include <render/CameraProjection.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/LinkedViewFrame.h>
#include <render/extract/Camera.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace
{

// What the vertex shaders compute (engine/shaders/eye_relative_position.glsli), and the
// world-space product it replaced.
Vec4 ClipFromEye(const CameraRenderData& camera, const Vec3d& world)
{
    const Vec3d fromEye = world - camera.Position;
    return MakeEyeRelativeViewProjection(camera).Matrix.Transposed() * Vec4{ fromEye.X, fromEye.Y, fromEye.Z, 1.0f };
}

Vec4 ClipFromWorld(const CameraRenderData& camera, const Vec3d& world)
{
    return camera.ViewProjection * Vec4{ world.X, world.Y, world.Z, 1.0f };
}

CameraRenderData LookingAt(const Mat4& projection, const Vec3d& eye, const Vec3d& target)
{
    CameraRenderData camera;
    camera.Position = eye;
    camera.View = Mat4::MakeLookAt(eye, target, Vec3d::Up());
    camera.Projection = projection;
    camera.ViewProjection = camera.Projection * camera.View;
    return camera;
}

using ClipFunction = Vec4 (*)(const CameraRenderData&, const Vec3d&);
using Triangle = std::array<Vec3d, 3>;

// The depth a rasterizer interpolates across `clip` at `ndc`, from the clip positions as rounded.
double InterpolatedDepth(const std::array<Vec4, 3>& clip, const Vec2d& ndc)
{
    using Row = Vec<3, double>;
    const auto position = [&](int i) { return Row(clip[i].X, clip[i].Y, clip[i].W); };
    const Row across = position(1).Cross(position(2)) * static_cast<double>(clip[0].Z)
                     + position(2).Cross(position(0)) * static_cast<double>(clip[1].Z)
                     + position(0).Cross(position(1)) * static_cast<double>(clip[2].Z);
    return across.Dot(Row(ndc.X, ndc.Y, 1.0)) / position(0).Dot(position(1).Cross(position(2)));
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
// in steps of 2^-24, with the wall `distance` from the origin along X and Z.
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
        const auto depth = [&](const Triangle& triangle) {
            std::array<Vec4, 3> clipped;
            for (std::size_t i = 0; i < triangle.size(); ++i)
                clipped[i] = clip(camera, triangle[i]);
            return InterpolatedDepth(clipped, Vec2d{ view.NdcX, view.NdcY });
        };
        worst = std::max(worst, std::abs(depth(wall) - depth(opening)));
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

// How far nearer than the wall `surface` draws at the middle of its lower right half, in steps of 2^-24.
double StepsInFrontOfWall(const CameraRenderData& camera, const Triangle& surface, const Triangle& wall)
{
    const auto clipped = [&](const Triangle& triangle) {
        return std::array<Vec4, 3>{ ClipFromEye(camera, triangle[0]), ClipFromEye(camera, triangle[1]),
                                    ClipFromEye(camera, triangle[2]) };
    };
    const Vec4 middle = ClipFromEye(camera, (surface[0] + surface[1] + surface[2]) * (1.0f / 3.0f));
    const Vec2d ndc{ middle.X / middle.W, middle.Y / middle.W };
    return std::ldexp(InterpolatedDepth(clipped(wall), ndc) - InterpolatedDepth(clipped(surface), ndc), 24);
}

struct TiltedWallMargins
{
    double Lifted = std::numeric_limits<double>::infinity();
    double Flat = std::numeric_limits<double>::infinity();
};

TiltedWallMargins WorstTiltedWallMargins(float distance)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    TiltedWallMargins worst;
    for (int turn = 0; turn < 24; ++turn)
        for (const float pitch : { -0.71f, -0.23f, 0.31f, 0.87f })
            for (const float away : { 0.3f, 0.7f, 1.5f, 4.0f, 11.0f })
            {
                const TiltedWall wall(distance, 0.07f + 0.2618f * static_cast<float>(turn), pitch);
                const ApertureFrame& opening = wall.Opening;
                const Vec3d eye = opening.Origin + opening.Normal * away + opening.Right * (0.4f * away);
                const CameraRenderData camera = LookingAt(projection, eye, opening.Origin);
                const Triangle face = wall.Face();
                worst.Lifted = std::min(worst.Lifted, StepsInFrontOfWall(
                    camera, LowerRightHalf(MakeLinkedViewSurface(opening, camera, {})), face));
                worst.Flat = std::min(worst.Flat, StepsInFrontOfWall(
                    camera, LowerRightHalf(opening.Origin, opening.Right * opening.HalfExtents.X,
                                           opening.Up * opening.HalfExtents.Y), face));
            }
    return worst;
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
    constexpr double kTieMargin = -LinkedViewSurfaceDepthBias::Constant;

    for (const float distance : { 0.0f, 50.0f, 212.0f, 1000.0f })
        EXPECT_LT(WorstCoplanarDepthError(distance, ClipFromEye), kEyeRelativeSteps) << distance << " m";
    for (const float distance : { 212.0f, 1000.0f })
        EXPECT_GT(WorstCoplanarDepthError(distance, ClipFromWorld), kTieMargin) << distance << " m";
}

TEST(LinkedViewSurface, DrawsOverATiltedWallItLiesFlatOnKilometresFromTheOrigin)
{
    constexpr double kBias = -LinkedViewSurfaceDepthBias::Constant;
    for (const float distance : { 0.0f, 212.0f, 1000.0f, 4000.0f })
        EXPECT_GT(WorstTiltedWallMargins(distance).Lifted + kBias, 0.0) << distance << " m";
    for (const float distance : { 1000.0f, 4000.0f })
        EXPECT_LT(WorstTiltedWallMargins(distance).Flat + kBias, 0.0) << distance << " m";
}
