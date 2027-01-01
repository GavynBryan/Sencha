#include "viewport/PixelProjection.h"

#include <math/ClipDepth.h>
#include <render/extract/Camera.h>

namespace
{
constexpr float kBehindEye = 1.0e-8f;
constexpr float kSegmentCutDepth = 0.01f; // metres; nearer the eye, pixels run off to infinity
// What a pixel is taken to span where nothing projects to measure it by.
constexpr float kUnmeasuredMetresPerPixel = 0.01f;

Vec3d ViewAxis(const Mat4& view, int row)
{
    return Vec3d(view[row][0], view[row][1], view[row][2]);
}

Vec3d Unprojected(const Mat4& inverse, float clipX, float clipY, float clipDepth)
{
    const Vec4 world = inverse * Vec4(clipX, clipY, clipDepth, 1.0f);
    return Vec3d(world.X, world.Y, world.Z) / world.W;
}
} // namespace

PixelProjection::PixelProjection(const CameraRenderData& camera, const Rect2d& region)
    : PixelRegion(region)
    , ViewProjection(camera.ViewProjection)
    , InverseViewProjection(camera.ViewProjection.Inverse())
    , ScreenRight(ViewAxis(camera.View, 0))
    , ScreenUp(ViewAxis(camera.View, 1))
    , ScreenForward(-ViewAxis(camera.View, 2))
{
}

Ray3d PixelProjection::RayThroughPixel(Vec2d pixel) const
{
    if (PixelRegion.Width() <= 0.0f || PixelRegion.Height() <= 0.0f)
        return {};
    // No Y flip: the render path's is in the matrix.
    const float clipX = (pixel.X - PixelRegion.Position.X) / PixelRegion.Width() * 2.0f - 1.0f;
    const float clipY = (pixel.Y - PixelRegion.Position.Y) / PixelRegion.Height() * 2.0f - 1.0f;
    const Vec3d origin = Unprojected(InverseViewProjection, clipX, clipY, kNearPlaneDepth);
    const Vec3d target = Unprojected(InverseViewProjection, clipX, clipY, kFarPlaneDepth);
    return Ray3d(origin, (target - origin).Normalized());
}

float ProjectedSegment::ShareAt(float onScreen) const
{
    const float ahead = onScreen * From.Depth;
    const float within = ahead / ((1.0f - onScreen) * To.Depth + ahead);
    return FromShare + (ToShare - FromShare) * within;
}

Vec4 PixelProjection::ClipOf(const Vec3d& world) const
{
    return ViewProjection * Vec4(world.X, world.Y, world.Z, 1.0f);
}

std::optional<ProjectedPoint> PixelProjection::WorldToPixel(const Vec3d& world) const
{
    const Vec4 clip = ClipOf(world);
    return clip.W > kBehindEye ? std::optional(PixelOf(clip)) : std::nullopt;
}

std::optional<ProjectedSegment> PixelProjection::SegmentToPixels(const Vec3d& from, const Vec3d& to) const
{
    const Vec4 start = ClipOf(from);
    const Vec4 end = ClipOf(to);
    if (start.W < kSegmentCutDepth && end.W < kSegmentCutDepth)
        return std::nullopt;
    const float cut = (kSegmentCutDepth - start.W) / (end.W - start.W);
    const float first = start.W < kSegmentCutDepth ? cut : 0.0f;
    const float last = end.W < kSegmentCutDepth ? cut : 1.0f;
    return ProjectedSegment{ .From = PixelOf(start + (end - start) * first),
                             .To = PixelOf(start + (end - start) * last),
                             .FromShare = first,
                             .ToShare = last };
}

ProjectedPoint PixelProjection::PixelOf(const Vec4& clip) const
{
    const Vec2d across(clip.X / clip.W * 0.5f + 0.5f, clip.Y / clip.W * 0.5f + 0.5f);
    return ProjectedPoint{ .Pixel = PixelRegion.Position
                               + Vec2d(across.X * PixelRegion.Width(), across.Y * PixelRegion.Height()),
                           .Depth = clip.W };
}

float PixelProjection::WorldSizeForPixels(const Vec3d& at, float pixels) const
{
    const std::optional<ProjectedPoint> from = WorldToPixel(at);
    const std::optional<ProjectedPoint> to = WorldToPixel(at + ScreenRight);
    const float pixelsPerMetre = from && to ? (to->Pixel - from->Pixel).Magnitude() : 0.0f;
    return pixelsPerMetre > 1.0e-6f ? pixels / pixelsPerMetre : pixels * kUnmeasuredMetresPerPixel;
}
