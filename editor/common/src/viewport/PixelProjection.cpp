#include "viewport/PixelProjection.h"

#include <math/ClipDepth.h>
#include <render/extract/Camera.h>

namespace
{
constexpr float kBehindEye = 1.0e-8f;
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

std::optional<ProjectedPoint> PixelProjection::WorldToPixel(const Vec3d& world) const
{
    const Vec4 clip = ViewProjection * Vec4(world.X, world.Y, world.Z, 1.0f);
    if (clip.W <= kBehindEye)
        return std::nullopt;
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
