#include "viewport/OrbitCamera.h"
#include "viewport/PixelProjection.h"

#include <render/extract/Camera.h>

#include <gtest/gtest.h>

#include <cmath>
#include <optional>

namespace
{
double DistanceToRay(Vec3d point, const Ray3d& ray)
{
    const Vec3d w = point - ray.Origin;
    return (w - ray.Direction * w.Dot(ray.Direction)).Magnitude();
}

OrbitCamera LookingAt(Vec3d target)
{
    OrbitCamera camera;
    camera.Target = target;
    camera.Yaw = 0.7f;
    camera.Pitch = 0.3f;
    camera.Distance = 6.0f;
    return camera;
}
} // namespace

// The round trip that every pick and drag relies on, through the untouched
// clip space and through a camera, in a rectangle that is not at the window's corner.
TEST(PixelProjection, AWorldPointToAPixelAndBackIsARayThroughThePoint)
{
    const Rect2d region = Rect2d::FromMinMax(Vec2d(40.0f, 25.0f), Vec2d(440.0f, 225.0f));
    const Vec3d target(2.0f, 1.0f, -3.0f);
    const PixelProjection clip(CameraRenderData{}, region);
    const PixelProjection seen(LookingAt(target).BuildRenderData(2.0f), region);
    for (const Vec3d& offset : { Vec3d(0.0f, 0.0f, 0.0f), Vec3d(0.5f, -0.25f, 0.6f), Vec3d(-0.4f, 0.8f, 0.2f) })
    {
        const std::optional<ProjectedPoint> inClip = clip.WorldToPixel(offset);
        ASSERT_TRUE(inClip.has_value());
        EXPECT_LT(DistanceToRay(offset, clip.RayThroughPixel(inClip->Pixel)), 1.0e-4);
        const std::optional<ProjectedPoint> inView = seen.WorldToPixel(target + offset);
        ASSERT_TRUE(inView.has_value());
        EXPECT_LT(DistanceToRay(target + offset, seen.RayThroughPixel(inView->Pixel)), 1.0e-3);
    }
}

TEST(PixelProjection, WhatTheCameraLooksAtIsTheRectanglesMiddleAndNothingBehindTheEyeShows)
{
    const Vec3d target(2.0f, 1.0f, -3.0f);
    const OrbitCamera camera = LookingAt(target);
    const PixelProjection projection(camera.BuildRenderData(2.0f),
                                     Rect2d::FromMinMax(Vec2d(40.0f, 25.0f), Vec2d(440.0f, 225.0f)));
    const std::optional<ProjectedPoint> middle = projection.WorldToPixel(target);
    ASSERT_TRUE(middle.has_value());
    EXPECT_NEAR(middle->Pixel.X, 240.0f, 1.0e-2f);
    EXPECT_NEAR(middle->Pixel.Y, 125.0f, 1.0e-2f);
    EXPECT_NEAR(middle->Depth, 6.0f, 1.0e-3f) << "metres in front of the eye";
    EXPECT_FALSE(projection.WorldToPixel(camera.Eye() * 2.0f - target).has_value());
}

TEST(PixelProjection, TheScreensDirectionsAndSizesAreTheCameras)
{
    const Vec3d target(2.0f, 1.0f, -3.0f);
    const PixelProjection projection(LookingAt(target).BuildRenderData(2.0f), Rect2d(0.0f, 0.0f, 400.0f, 200.0f));
    const Vec2d middle = projection.WorldToPixel(target)->Pixel;
    const float metres = projection.WorldSizeForPixels(target, 50.0f);
    const Vec2d right = projection.WorldToPixel(target + projection.Right() * metres)->Pixel;
    const Vec2d up = projection.WorldToPixel(target + projection.Up() * metres)->Pixel;
    EXPECT_NEAR(right.X - middle.X, 50.0f, 0.1f);
    EXPECT_NEAR(right.Y, middle.Y, 0.1f);
    EXPECT_NEAR(up.Y - middle.Y, -50.0f, 0.1f) << "up the screen is a smaller y";
    EXPECT_NEAR((projection.RayThroughPixel(middle).Direction - projection.Forward()).Magnitude(), 0.0f, 1.0e-3f);
}

// Half the pixels of a line running away from the eye are not half its length.
TEST(PixelProjection, APointOnADrawnLineIsFoundWhereItLiesAlongTheLine)
{
    const Vec3d target(2.0f, 1.0f, -3.0f);
    const OrbitCamera camera = LookingAt(target);
    const PixelProjection projection(camera.BuildRenderData(2.0f), Rect2d(0.0f, 0.0f, 400.0f, 200.0f));
    const Vec3d ahead = projection.Forward();
    const Vec3d from = camera.Eye() + ahead * 1.0f + projection.Right() * 0.3f;
    const Vec3d behind = camera.Eye() - ahead * 5.0f + projection.Right() * 0.3f;
    const Vec3d to = camera.Eye() + ahead * 40.0f - projection.Right() * 4.0f;
    for (const Vec3d& start : { from, behind })
        for (const float share : { 0.2f, 0.5f, 0.9f })
        {
            const std::optional<ProjectedPoint> at = projection.WorldToPixel(start + (to - start) * share);
            const std::optional<ProjectedSegment> seen = projection.SegmentToPixels(start, to);
            ASSERT_TRUE(at && seen);
            const Vec2d drawn = seen->To.Pixel - seen->From.Pixel;
            const float onScreen = (at->Pixel - seen->From.Pixel).Magnitude() / drawn.Magnitude();
            EXPECT_NEAR(seen->ShareAt(onScreen), share, 0.01f);
        }
    EXPECT_FALSE(projection.SegmentToPixels(behind, behind - ahead).has_value());
}
