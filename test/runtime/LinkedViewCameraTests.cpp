#include "LinkedViewTestScene.h"

#include <math/ClipDepth.h>
#include <render/LinkedViewCamera.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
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

TEST(ObliqueProjection, ThePlaneIsTheNearPlaneAndBehindItIsClipped)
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
    EXPECT_NEAR(depth(onPlane), kNearPlaneDepth, 1.0e-4f);
    EXPECT_NEAR(depth(onPlane + Vec3d(0.0f, 0.5f, 0.0f)), kNearPlaneDepth, 1.0e-4f);
    EXPECT_TRUE(IsNearerDepth(depth(Vec3d(0.0f, 0.0f, -1.0f)), kNearPlaneDepth));
    const float past = depth(Vec3d(0.0f, 0.0f, -20.0f));
    EXPECT_TRUE(IsNearerDepth(kNearPlaneDepth, past));
    EXPECT_TRUE(IsNearerDepth(past, kFarPlaneDepth));
}

TEST(CarriedCamera, TheFarSideLinesUpWithTheNearApertureOnScreen)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.4f, 1.6f, 6.0f }, 10.0f);
    const Transform3f mapping = ApertureMapping(kNearEnd, kFarEnd);
    const CameraRenderData carried = CarryCameraThroughLink(eye, eye.Projection, mapping, kFarEnd);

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

// A view seen through a view: carried twice, the eye is where one carry through both
// mappings puts it, and the exit plane is built on the untilted projection, never on
// the first view's oblique one, so its far plane is the one-carry far plane too.
TEST(CarriedCamera, CarriedAgainItIsTheEyeCarriedThroughBothMappings)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.4f, 1.6f, 6.0f }, 10.0f);
    const Transform3f first = ApertureMapping(kNearEnd, kFarEnd);
    // A second link whose near end stands twelve metres in front of the first's far end, facing back at it.
    const ApertureFrame secondNear = Aperture(Vec3d{ 52.0f, 1.5f, 0.0f }, 90.0f);
    const ApertureFrame secondFar = Aperture(Vec3d{ 100.0f, 1.5f, 20.0f }, 0.0f);
    const Transform3f second = ApertureMapping(secondNear, secondFar);

    const CameraRenderData once = CarryCameraThroughLink(eye, eye.Projection, first, kFarEnd);
    const CameraRenderData twice = CarryCameraThroughLink(once, eye.Projection, second, secondFar);
    const CameraRenderData through = CarryCameraThroughLink(eye, eye.Projection, second * first, secondFar);
    EXPECT_NEAR((twice.Position - through.Position).Magnitude(), 0.0f, 1.0e-3f);
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
        {
            EXPECT_NEAR(twice.View[row][col], through.View[row][col], 1.0e-3f) << row << "," << col;
            EXPECT_NEAR(twice.Projection[row][col], through.Projection[row][col],
                        1.0e-3f * std::max(1.0f, std::abs(through.Projection[row][col])))
                << row << "," << col;
        }

    // Lined up with the main image, and clipped at the second far end.
    const Vec3d far = secondFar.Origin + secondFar.Normal * 5.0f + Vec3d(0.3f, -0.2f, 0.0f);
    const Vec3d near = first.InverseTransformPoint(second.InverseTransformPoint(far));
    const Vec4 seenNear = Clip(eye.ViewProjection, near);
    const Vec4 seenFar = Clip(twice.ViewProjection, far);
    EXPECT_NEAR(seenFar.X / seenFar.W, seenNear.X / seenNear.W, 1.0e-3f);
    EXPECT_NEAR(seenFar.Y / seenFar.W, seenNear.Y / seenNear.W, 1.0e-3f);
    const Vec4 onPlane = Clip(twice.ViewProjection, secondFar.Origin);
    EXPECT_NEAR(onPlane.Z / onPlane.W, kNearPlaneDepth, 1.0e-3f);

    // Built on the first view's oblique projection instead, the far plane tilts again.
    const CameraRenderData stacked = CarryCameraThroughLink(once, once.Projection, second, secondFar);
    float difference = 0.0f;
    for (int col = 0; col < 4; ++col)
        difference = std::max(difference, std::abs(stacked.Projection[2][col] - through.Projection[2][col]));
    EXPECT_GT(difference, 1.0e-3f) << "the rule would be untested if stacking changed nothing";
}

// A view draws only inside its aperture's screen bounds, so its cull frustum is moved
// in to them: nothing whose own bounds reach that rectangle is culled.
TEST(CarriedCamera, TheNarrowedFrustumKeepsEverythingThatReachesItsBounds)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
    const NdcBounds bounds{ .Min = { -0.3f, -0.1f }, .Max = { 0.2f, 0.5f } };
    const Frustum narrowed = NarrowFrustumToBounds(eye.ViewFrustum, eye.ViewProjection, bounds);
    std::uint32_t kept = 0;
    std::uint32_t culled = 0;
    for (float x = -12.0f; x <= 12.0f; x += 0.75f)
        for (float y = -6.0f; y <= 9.0f; y += 0.75f)
            for (const float z : { 2.0f, -4.0f, -20.0f })
            {
                const Aabb3d box = Aabb3d::FromCenterHalfExtent(Vec3d(x, y, z), Vec3d(0.2f, 0.2f, 0.2f));
                const NdcBounds onScreen = ProjectToNdc(box, eye.ViewProjection);
                if (onScreen.IsEmpty() || onScreen.WholeView || !eye.ViewFrustum.IntersectsAabb(box))
                    continue;
                if (!ClipBounds(onScreen, bounds).IsEmpty())
                {
                    EXPECT_TRUE(narrowed.IntersectsAabb(box)) << x << "," << y << "," << z;
                    ++kept;
                }
                else if (!narrowed.IntersectsAabb(box))
                    ++culled;
            }
    EXPECT_GT(kept, 10u);
    EXPECT_GT(culled, 100u) << "what lands outside the bounds is culled";
    EXPECT_EQ(narrowed.Planes[Frustum::Near], eye.ViewFrustum.Planes[Frustum::Near]);
    EXPECT_EQ(narrowed.Planes[Frustum::Far], eye.ViewFrustum.Planes[Frustum::Far]);

    // The whole view narrows nothing.
    const Frustum whole =
        NarrowFrustumToBounds(eye.ViewFrustum, eye.ViewProjection, NdcBounds{ .WholeView = true });
    for (int plane = 0; plane < Frustum::PlaneCount; ++plane)
        EXPECT_EQ(whole.Planes[plane], eye.ViewFrustum.Planes[plane]);
}

TEST(CarriedCamera, NothingBetweenTheEyeAndTheExitPlaneSurvives)
{
    const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 3.0f }, 0.0f);
    const CameraRenderData carried = CarryCameraThroughLink(eye, eye.Projection, ApertureMapping(kNearEnd, kFarEnd), kFarEnd);

    // Behind the far end (the recess the carried eye stands in) and in front of it.
    const Vec3d behind{ 39.0f, 1.5f, 0.0f };
    const Vec3d past{ 45.0f, 1.5f, 0.0f };
    const Vec4 behindClip = Clip(carried.ViewProjection, behind);
    const Vec4 pastClip = Clip(carried.ViewProjection, past);
    EXPECT_TRUE(IsNearerDepth(behindClip.Z / behindClip.W, kNearPlaneDepth));
    EXPECT_TRUE(IsNearerDepth(kNearPlaneDepth, pastClip.Z / pastClip.W));
    EXPECT_TRUE(IsNearerDepth(pastClip.Z / pastClip.W, kFarPlaneDepth));

    // Culling agrees: the frustum's near plane is the exit plane.
    EXPECT_FALSE(carried.ViewFrustum.IntersectsAabb(Aabb3d::FromCenterHalfExtent(behind, Vec3d(0.2f, 0.2f, 0.2f))));
    EXPECT_TRUE(carried.ViewFrustum.IntersectsAabb(Aabb3d::FromCenterHalfExtent(past, Vec3d(0.2f, 0.2f, 0.2f))));
}

TEST(CarriedCamera, TheFrustumsNearPlaneIsTheExitPlaneAKilometreFromTheOrigin)
{
    for (const float offset : { 0.0f, 1000.0f })
    {
        const Vec3d shift{ offset, 0.0f, offset };
        const ApertureFrame nearEnd = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f } + shift, 180.0f);
        const ApertureFrame farEnd = Aperture(Vec3d{ 40.0f, 1.5f, 0.0f } + shift, -90.0f);
        const CameraRenderData eye = Eye(Vec3d{ 0.3f, 1.6f, 3.0f } + shift, 20.0f, -5.0f);
        const CameraRenderData carried = CarryCameraThroughLink(eye, eye.Projection, ApertureMapping(nearEnd, farEnd), farEnd);
        ASSERT_NE(carried.Projection, eye.Projection) << "the oblique near plane is in use";

        const Plane exit = Plane::FromNormalAndPoint(farEnd.Normal, farEnd.Origin);
        const Plane& near = carried.ViewFrustum.Planes[Frustum::Near];
        EXPECT_NEAR(near.Normal.Dot(exit.Normal), 1.0f, 1.0e-5f) << offset << " m";
        EXPECT_NEAR(near.D, exit.D, 1.0e-3f) << offset << " m";
    }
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
        ASSERT_TRUE(IsBetweenDepthPlanes(seenNear.Z / seenNear.W));

        const CameraRenderData carried = CarryCameraThroughLink(eye, eye.Projection, mapping, kFarEnd);
        const Vec4 seenFar = Clip(carried.ViewProjection, far);
        ASSERT_GT(seenFar.W, 0.0f);
        EXPECT_TRUE(IsNearerDepth(kNearPlaneDepth, seenFar.Z / seenFar.W))
            << inFront << " m in front: the far floor at the exit is clipped";
        EXPECT_TRUE(IsNearerDepth(seenFar.Z / seenFar.W, kFarPlaneDepth));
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
        const CameraRenderData carried = CarryCameraThroughLink(eye, eye.Projection, mapping, kFarEnd);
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
    // The matrix holds far / (far - near), which rounds near by a float's step at 1 times far.
    constexpr float kMatrixRounding = kFar * std::numeric_limits<float>::epsilon();
    EXPECT_NEAR(NearPlaneDistance(MakeVulkanOrthographic(-4.0f, 4.0f, -3.0f, 3.0f, 0.25f, kFar)), 0.25f,
                kMatrixRounding);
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

TEST(LinkedViewScreen, AScissorsScreenBoundsAreItsPixelsEdges)
{
    const RenderExtent extent{ 1280, 720 };
    const NdcBounds whole = ScissorScreenBounds(PixelRect{ 0, 0, 1280, 720 }, extent);
    EXPECT_FLOAT_EQ(whole.Min[0], -1.0f);
    EXPECT_FLOAT_EQ(whole.Min[1], -1.0f);
    EXPECT_FLOAT_EQ(whole.Max[0], 1.0f);
    EXPECT_FLOAT_EQ(whole.Max[1], 1.0f);

    // The scissor around bounds holds them, and its own scissor is itself.
    const NdcBounds bounds{ .Min = { -0.31f, 0.12f }, .Max = { 0.47f, 0.66f } };
    const PixelRect scissor = ScissorForBounds(bounds, extent);
    const NdcBounds covered = ScissorScreenBounds(scissor, extent);
    EXPECT_LE(covered.Min[0], bounds.Min[0]);
    EXPECT_LE(covered.Min[1], bounds.Min[1]);
    EXPECT_GE(covered.Max[0], bounds.Max[0]);
    EXPECT_GE(covered.Max[1], bounds.Max[1]);
    const PixelRect again = ScissorForBounds(covered, extent);
    EXPECT_LE(again.X, scissor.X);
    EXPECT_GE(again.X + static_cast<std::int32_t>(again.Width), scissor.X + static_cast<std::int32_t>(scissor.Width));
    EXPECT_TRUE(ScissorScreenBounds(PixelRect{}, extent).IsEmpty());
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
