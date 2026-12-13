#include "LinkedViewTestScene.h"

#include <render/LinkedViewCamera.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <optional>

using namespace LinkedViewTestScene;

namespace
{
Vec4 Clip(const Mat4& viewProjection, const Vec3d& point)
{
    return viewProjection * Vec4(point.X, point.Y, point.Z, 1.0f);
}

bool AllFinite(const Mat4& m)
{
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            if (!std::isfinite(m[row][col]))
                return false;
    return true;
}

// The near end faces +Z at the origin; the far end faces +X forty metres away.
const ApertureFrame kNearEnd = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f);
const ApertureFrame kFarEnd = Aperture(Vec3d{ 40.0f, 1.5f, 0.0f }, -90.0f);
} // namespace

TEST(ObliqueProjection, ThePlaneAtTheNearDistanceGivesBackTheProjection)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(60.0f), 1.5f, kNear, kFar);
    const Mat4 oblique = MakeObliqueProjection(projection, Vec4(0.0f, 0.0f, -1.0f, -kNear));
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            EXPECT_NEAR(oblique[row][col], projection[row][col], 1.0e-4f * std::max(1.0f, std::abs(projection[row][col])))
                << row << "," << col;
}

TEST(ObliqueProjection, ThePlaneIsDepthZeroAndBehindItIsClipped)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(60.0f), 1.5f, kNear, kFar);
    // A plane tilted across the view, two metres ahead on the axis, keeping what is past it.
    const Vec3d normal = Vec3d(0.3f, 0.0f, -1.0f).Normalized();
    const Vec3d onPlane(0.0f, 0.0f, -2.0f);
    const Vec4 plane(normal.X, normal.Y, normal.Z, -normal.Dot(onPlane));
    const Mat4 oblique = MakeObliqueProjection(projection, plane);

    const auto depth = [&](Vec3d point) {
        const Vec4 clip = oblique * Vec4(point.X, point.Y, point.Z, 1.0f);
        return clip.Z / clip.W;
    };
    EXPECT_NEAR(depth(onPlane), 0.0f, 1.0e-4f);
    EXPECT_NEAR(depth(onPlane + Vec3d(0.0f, 0.5f, 0.0f)), 0.0f, 1.0e-4f);
    EXPECT_LT(depth(Vec3d(0.0f, 0.0f, -1.0f)), 0.0f);
    const float past = depth(Vec3d(0.0f, 0.0f, -20.0f));
    EXPECT_GT(past, 0.0f);
    EXPECT_LT(past, 1.0f);
}

TEST(CarriedCamera, TheFarSideLinesUpWithTheNearApertureOnScreen)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.4f, 1.6f, 6.0f }, 10.0f);
    const Transform3f mapping = ApertureMapping(kNearEnd, kFarEnd);
    const CameraRenderData carried = CarryCameraThroughLink(eye, mapping, kFarEnd);

    for (const Vec3d far : { Vec3d{ 43.0f, 1.0f, 0.5f }, Vec3d{ 47.0f, 2.5f, -1.0f }, Vec3d{ 41.0f, 1.5f, 0.0f } })
    {
        const Vec3d near = mapping.InverseTransformPoint(far);
        const Vec4 seenNear = Clip(eye.ViewProjection, near);
        const Vec4 seenFar = Clip(carried.ViewProjection, far);
        EXPECT_NEAR(seenFar.X / seenFar.W, seenNear.X / seenNear.W, 1.0e-3f);
        EXPECT_NEAR(seenFar.Y / seenFar.W, seenNear.Y / seenNear.W, 1.0e-3f);
    }
    const Vec3d carriedEye = mapping.TransformPoint(eye.Position);
    EXPECT_NEAR((carried.Position - carriedEye).Magnitude(), 0.0f, 1.0e-4f);
    EXPECT_FALSE(carried.ExcludedEntity.IsValid());
}

TEST(CarriedCamera, NothingBetweenTheEyeAndTheExitPlaneSurvives)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 3.0f }, 0.0f);
    const CameraRenderData carried = CarryCameraThroughLink(eye, ApertureMapping(kNearEnd, kFarEnd), kFarEnd);

    // Behind the far end (the recess the carried eye stands in) and in front of it.
    const Vec3d behind{ 39.0f, 1.5f, 0.0f };
    const Vec3d past{ 45.0f, 1.5f, 0.0f };
    const Vec4 behindClip = Clip(carried.ViewProjection, behind);
    const Vec4 pastClip = Clip(carried.ViewProjection, past);
    EXPECT_LT(behindClip.Z / behindClip.W, 0.0f);
    EXPECT_GT(pastClip.Z / pastClip.W, 0.0f);
    EXPECT_LT(pastClip.Z / pastClip.W, 1.0f);

    // Culling agrees: the frustum's near plane is the exit plane.
    EXPECT_FALSE(carried.ViewFrustum.IntersectsAabb(Aabb3d::FromCenterHalfExtent(behind, Vec3d(0.2f, 0.2f, 0.2f))));
    EXPECT_TRUE(carried.ViewFrustum.IntersectsAabb(Aabb3d::FromCenterHalfExtent(past, Vec3d(0.2f, 0.2f, 0.2f))));
}

TEST(CarriedCamera, StandingInTheApertureTheFarFloorAtTheExitIsDrawn)
{
    const Transform3f mapping = ApertureMapping(kNearEnd, kFarEnd);
    // Five centimetres behind the near end, just above its bottom edge: the far
    // floor five centimetres past the exit.
    const Vec3d near{ 0.6f, 0.02f, -0.05f };
    const Vec3d far = mapping.TransformPoint(near);
    for (const float inFront : { 0.0f, 0.02f })
    {
        const CameraRenderData eye = Eye(Vec3d{ -0.6f, 1.6f, inFront }, 0.0f, -60.0f);
        const Vec4 seenNear = Clip(eye.ViewProjection, near);
        ASSERT_GT(seenNear.W, 0.0f);
        ASSERT_LT(std::abs(seenNear.X), seenNear.W) << "the main view's screen holds the point";
        ASSERT_LT(std::abs(seenNear.Y), seenNear.W);
        ASSERT_GT(seenNear.Z, 0.0f);

        const CameraRenderData carried = CarryCameraThroughLink(eye, mapping, kFarEnd);
        const Vec4 seenFar = Clip(carried.ViewProjection, far);
        ASSERT_GT(seenFar.W, 0.0f);
        EXPECT_GT(seenFar.Z / seenFar.W, 0.0f) << inFront << " m in front: the far floor at the exit is clipped";
        EXPECT_LT(seenFar.Z / seenFar.W, 1.0f);
        EXPECT_NEAR(seenFar.X / seenFar.W, seenNear.X / seenNear.W, 1.0e-3f);
        EXPECT_NEAR(seenFar.Y / seenFar.W, seenNear.Y / seenNear.W, 1.0e-3f);
        EXPECT_TRUE(carried.ViewFrustum.IntersectsAabb(Aabb3d::FromCenterHalfExtent(far, Vec3d(0.01f, 0.01f, 0.01f))));
    }
}

TEST(CarriedCamera, StaysFiniteWithTheEyeOnThePlaneOrGrazingIt)
{
    const Transform3f mapping = ApertureMapping(kNearEnd, kFarEnd);
    // On the plane, a hair in front of it, and looking along it.
    for (const CameraRenderData& eye : { Eye(Vec3d{ 0.0f, 1.5f, 0.0f }, 0.0f), Eye(Vec3d{ 0.2f, 1.5f, 1.0e-5f }, 0.0f),
                                         Eye(Vec3d{ 0.0f, 1.5f, 0.05f }, 89.0f), Eye(Vec3d{ 0.0f, 1.5f, 2.0f }, 88.0f, 30.0f) })
    {
        const CameraRenderData carried = CarryCameraThroughLink(eye, mapping, kFarEnd);
        EXPECT_TRUE(AllFinite(carried.Projection));
        EXPECT_TRUE(AllFinite(carried.ViewProjection));
        // Nearer the plane than the near distance the main projection is kept;
        // farther, the near plane is the far aperture's.
        const float eyeBehind = -ApertureSignedDistance(kFarEnd, carried.Position);
        EXPECT_GE(eyeBehind, -1.0e-4f);
        if (eyeBehind < kNear)
        {
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 4; ++col)
                    EXPECT_EQ(carried.Projection[row][col], eye.Projection[row][col]) << row << "," << col;
        }
        else
        {
            const float planeOffset = carried.ViewFrustum.Planes[Frustum::Near].SignedDistanceTo(carried.Position);
            EXPECT_NEAR(planeOffset, -eyeBehind, 1.0e-4f);
        }
    }
}

TEST(ApertureOpening, IsThePlaneInsideTheRectangle)
{
    struct Case
    {
        Vec3d Eye;
        bool InOpening;
    };
    const float tolerance = ApertureTolerance::PlaneSide;
    for (const Case& c : { Case{ { 0.0f, 1.5f, 0.0f }, true }, Case{ { 0.9f, 0.1f, 0.5f * tolerance }, true },
                           Case{ { 0.0f, 1.5f, -0.5f * tolerance }, true },
                           Case{ { 0.0f, 1.5f, 2.0f * tolerance }, false },
                           Case{ { 0.0f, 1.5f, -2.0f * tolerance }, false }, Case{ { 1.1f, 1.5f, 0.0f }, false },
                           Case{ { 0.0f, 3.1f, 0.0f }, false } })
        EXPECT_EQ(EyeInApertureOpening(kNearEnd, c.Eye), c.InOpening) << c.Eye.X << "," << c.Eye.Y << "," << c.Eye.Z;
}

// Every pixel's ray, from directions straight through the plane to along it.
TEST(ScreenSideBehindAperture, IsNegativeExactlyWhereTheRaysHeadBehindThePlane)
{
    struct Gaze
    {
        float Yaw;
        float Pitch;
    };
    for (const Gaze gaze : { Gaze{ 0.0f, 0.0f }, Gaze{ 40.0f, -10.0f }, Gaze{ 90.0f, 0.0f }, Gaze{ -75.0f, 30.0f },
                             Gaze{ 120.0f, 5.0f }, Gaze{ 180.0f, 0.0f }, Gaze{ 0.0f, 89.0f } })
    {
        const CameraRenderData eye = Eye(Vec3d{ 0.2f, 1.4f, 0.0f }, gaze.Yaw, gaze.Pitch);
        const std::optional<Vec3d> line = ScreenSideBehindAperture(eye.ViewProjection, kNearEnd);
        ASSERT_TRUE(line.has_value());
        const Mat4 inverse = eye.ViewProjection.Inverse();
        for (int i = 0; i <= 8; ++i)
            for (int j = 0; j <= 8; ++j)
            {
                const float x = -1.0f + 0.25f * static_cast<float>(i);
                const float y = -1.0f + 0.25f * static_cast<float>(j);
                const Vec4 world = inverse * Vec4(x, y, 0.5f, 1.0f);
                const Vec3d ray = Vec3d(world.X, world.Y, world.Z) / world.W - eye.Position;
                const float behind = -ray.Normalized().Dot(kNearEnd.Normal);
                if (std::abs(behind) < 1.0e-3f)
                    continue;
                const float side = line->X * x + line->Y * y + line->Z;
                EXPECT_EQ(side < 0.0f, behind > 0.0f)
                    << "yaw " << gaze.Yaw << " pitch " << gaze.Pitch << " at " << x << "," << y;
            }
    }
}

TEST(ScreenSideBehindAperture, NoneForAnOrthographicView)
{
    CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 0.0f }, 0.0f);
    eye.Projection = MakeVulkanOrthographic(-2.0f, 2.0f, -1.0f, 1.0f, kNear, kFar);
    eye.ViewProjection = eye.Projection * eye.View;
    EXPECT_FALSE(ScreenSideBehindAperture(eye.ViewProjection, kNearEnd).has_value());
}

TEST(NearPlaneDistance, ReadsTheNearDistanceOfAPerspectiveProjection)
{
    EXPECT_NEAR(NearPlaneDistance(MakeVulkanPerspective(ToRadians(60.0f), 1.5f, kNear, kFar)), kNear, 1.0e-6f);
}

TEST(NearPlaneDistance, ReadsTheNearDistanceOfAnOrthographicProjection)
{
    EXPECT_NEAR(NearPlaneDistance(MakeVulkanOrthographic(-4.0f, 4.0f, -3.0f, 3.0f, 0.25f, kFar)), 0.25f, 1.0e-6f);
}

TEST(NearPlaneDistance, ANamelessProjectionGivesTheMinimumDistance)
{
    EXPECT_FLOAT_EQ(NearPlaneDistance(Mat4::Identity()), kLinkedViewMinPlaneDistance);
}

TEST(LinkedViewScreen, TheAreaOfAnApertureSeenWholeAndFillingTheScreen)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 4.0f }, 0.0f);
    const NdcBounds seen = ApertureScreenBounds(kNearEnd, eye.ViewProjection);
    const float area = ScreenAreaFraction(seen);
    EXPECT_GT(area, 0.0f);
    EXPECT_LT(area, 1.0f);

    const CameraRenderData atThePlane = Eye(Vec3d{ 0.0f, 1.5f, 0.02f }, 0.0f);
    EXPECT_FLOAT_EQ(ScreenAreaFraction(ApertureScreenBounds(kNearEnd, atThePlane.ViewProjection)), 1.0f);
    EXPECT_FLOAT_EQ(ScreenAreaFraction(NdcBounds{}), 0.0f);
}

TEST(LinkedViewScreen, TheNearVolumeReachesAnApertureOnlyAtTheEye)
{
    EXPECT_TRUE(NearVolumeTouches(Eye(Vec3d{ 0.0f, 1.5f, 0.05f }, 0.0f), kNearEnd));
    EXPECT_TRUE(NearVolumeTouches(Eye(Vec3d{ 1.05f, 1.5f, 0.05f }, 0.0f), kNearEnd));
    EXPECT_FALSE(NearVolumeTouches(Eye(Vec3d{ 0.0f, 1.5f, 1.0f }, 0.0f), kNearEnd));
    EXPECT_FALSE(NearVolumeTouches(Eye(Vec3d{ 3.0f, 1.5f, 0.05f }, 0.0f), kNearEnd));
}

TEST(LinkedViewScreen, AScissorHoldsItsBoundsWithAPixelToSpare)
{
    const RenderExtent extent{ 200, 100 };
    NdcBounds bounds;
    bounds.Min[0] = -0.5f;
    bounds.Min[1] = 0.0f;
    bounds.Max[0] = 0.5f;
    bounds.Max[1] = 0.5f;
    EXPECT_EQ(ScissorForBounds(bounds, extent), (PixelRect{ .X = 49, .Y = 49, .Width = 102, .Height = 27 }));

    bounds.Min[0] = -3.0f;
    bounds.Max[0] = 3.0f;
    const PixelRect clipped = ScissorForBounds(bounds, extent);
    EXPECT_EQ(clipped.X, 0);
    EXPECT_EQ(clipped.Width, 200u);

    EXPECT_EQ(ScissorForBounds(NdcBounds{ .WholeView = true }, extent), (PixelRect{ .X = 0, .Y = 0, .Width = 200, .Height = 100 }));
    EXPECT_TRUE(ScissorForBounds(NdcBounds{}, extent).IsEmpty());
    EXPECT_TRUE(ScissorForBounds(bounds, RenderExtent{}).IsEmpty());
}

TEST(LinkedViewTargetExtent, IsTheMainExtentScaledAndClamped)
{
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 1920, 1080 }, 1.0f), (RenderExtent{ 1920, 1080 }));
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 1920, 1080 }, 0.5f), (RenderExtent{ 960, 540 }));
    // Past either end of the scale's range it is clamped, not refused.
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 1920, 1080 }, 4.0f), (RenderExtent{ 1920, 1080 }));
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 1920, 1080 }, 0.01f), (RenderExtent{ 480, 270 }));
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 1920, 1080 }, std::nanf("")), (RenderExtent{ 1920, 1080 }));
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 8000, 30 }, 1.0f),
              (RenderExtent{ LinkedViewTargetSize::kMaxSide, 30 }));
    EXPECT_EQ(LinkedViewTargetExtent(RenderExtent{ 40, 8 }, 0.25f),
              (RenderExtent{ LinkedViewTargetSize::kMinSide, LinkedViewTargetSize::kMinSide }));
    EXPECT_TRUE(LinkedViewTargetExtent(RenderExtent{ 0, 1080 }, 1.0f).IsEmpty());
}
