#include <render/LinkedViewCamera.h>

#include <math/ClipDepth.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>

#include <algorithm>
#include <cmath>

namespace
{
[[nodiscard]] float SignOf(float value)
{
    if (value > 0.0f)
        return 1.0f;
    if (value < 0.0f)
        return -1.0f;
    return 0.0f;
}

[[nodiscard]] float Dot4(const Vec4& a, const Vec4& b)
{
    return a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W;
}

[[nodiscard]] Vec4 RowOf(const Mat4& m, int row)
{
    return Vec4(m[row][0], m[row][1], m[row][2], m[row][3]);
}
} // namespace

Mat4 MakeObliqueProjection(const Mat4& projection, const Vec4& viewPlane)
{
    // Oblique near-plane clipping (Lengyel): the depth row gives the near plane's depth on viewPlane
    // and the far plane's at the old frustum's far corner.
    const Mat4 inverse = projection.Inverse();
    const Vec4 clipPlane = inverse.Transposed() * viewPlane;
    const Vec4 farCorner = inverse * Vec4(SignOf(clipPlane.X), SignOf(clipPlane.Y), kFarPlaneDepth, 1.0f);
    const float scale = (kNearPlaneDepth - kFarPlaneDepth) * Dot4(RowOf(projection, 3), farCorner)
                      / Dot4(viewPlane, farCorner);

    const Vec4 depthRow = RowOf(projection, 3) * kNearPlaneDepth - viewPlane * scale;
    Mat4 oblique = projection;
    for (int col = 0; col < 4; ++col)
        oblique[2][col] = depthRow[col];
    return oblique;
}

float NearPlaneDistance(const Mat4& projection)
{
    // Along the view axis, where clip z - kNearPlaneDepth * clip w is zero.
    const Vec4 fromNearPlane = RowOf(projection, 2) - RowOf(projection, 3) * kNearPlaneDepth;
    const float near = fromNearPlane.W / fromNearPlane.Z;
    return std::isfinite(near) && near > 0.0f ? near : kLinkedViewMinPlaneDistance;
}

Vec4 ViewSpacePlane(const Mat4& view, const Vec3d& normal, float offset)
{
    return view.Inverse().Transposed() * Vec4(normal.X, normal.Y, normal.Z, offset);
}

CameraRenderData CarryCameraThroughLink(const CameraRenderData& eye, const Mat4& projection,
                                        const Transform3f& mapping, const ApertureFrame& far)
{
    CameraRenderData carried;
    carried.Entity = eye.Entity;
    carried.TimeSeconds = eye.TimeSeconds;
    carried.Position = mapping.TransformPoint(eye.Position);
    carried.View = eye.View * mapping.ToMat4().AffineInverse();

    // Nearer the exit plane than the near distance, only the empty recess lies
    // between, and the untilted near plane serves.
    const bool clipAtExit = -ApertureSignedDistance(far, carried.Position) >= NearPlaneDistance(projection);
    const Plane exit = Plane::FromNormalAndPoint(far.Normal, far.Origin);
    carried.Projection = clipAtExit
        ? MakeObliqueProjection(projection, ViewSpacePlane(carried.View, exit.Normal, exit.D))
        : projection;
    carried.ViewProjection = carried.Projection * carried.View;
    carried.ViewFrustum = Frustum::FromViewProjection(carried.ViewProjection);
    return carried;
}

Frustum NarrowFrustumToBounds(const Frustum& frustum, const Mat4& viewProjection, const NdcBounds& bounds)
{
    if (bounds.WholeView || bounds.IsEmpty())
        return frustum;
    const auto onScreen = [](float bound) { return std::clamp(bound, -1.0f, 1.0f); };
    Frustum narrowed = frustum;
    narrowed.Planes[Frustum::Left] = Frustum::KeepingAtLeast(viewProjection, 0, onScreen(bounds.Min[0]));
    narrowed.Planes[Frustum::Right] = Frustum::KeepingAtMost(viewProjection, 0, onScreen(bounds.Max[0]));
    narrowed.Planes[Frustum::Bottom] = Frustum::KeepingAtLeast(viewProjection, 1, onScreen(bounds.Min[1]));
    narrowed.Planes[Frustum::Top] = Frustum::KeepingAtMost(viewProjection, 1, onScreen(bounds.Max[1]));
    return narrowed;
}

ApertureCorners CornersOf(const ApertureFrame& frame)
{
    const Vec3d right = frame.Right * frame.HalfExtents.X;
    const Vec3d up = frame.Up * frame.HalfExtents.Y;
    return ApertureCorners{ { frame.Origin - right - up, frame.Origin + right - up, frame.Origin + right + up,
                              frame.Origin - right + up } };
}

NdcBounds ApertureScreenBounds(const ApertureFrame& frame, const Mat4& viewProjection)
{
    const ApertureCorners corners = CornersOf(frame);
    Aabb3d box = Aabb3d::Empty();
    for (const Vec3d& point : corners.Points)
        box.ExpandToInclude(point);
    return ProjectToNdc(box, viewProjection);
}

float ScreenAreaFraction(const NdcBounds& bounds)
{
    if (bounds.WholeView)
        return 1.0f;
    if (bounds.IsEmpty())
        return 0.0f;
    const float width = std::clamp(bounds.Max[0], -1.0f, 1.0f) - std::clamp(bounds.Min[0], -1.0f, 1.0f);
    const float height = std::clamp(bounds.Max[1], -1.0f, 1.0f) - std::clamp(bounds.Min[1], -1.0f, 1.0f);
    return std::max(width, 0.0f) * std::max(height, 0.0f) * 0.25f;
}

bool NearVolumeTouches(const CameraRenderData& camera, const ApertureFrame& frame)
{
    const Mat4 inverse = camera.Projection.Inverse();
    float reach = 0.0f;
    for (int corner = 0; corner < 4; ++corner)
    {
        const Vec4 clip((corner & 1) != 0 ? 1.0f : -1.0f, (corner & 2) != 0 ? 1.0f : -1.0f, kNearPlaneDepth, 1.0f);
        const Vec4 fromEye = inverse * clip;
        if (std::abs(fromEye.W) <= 1.0e-12f)
            return false;
        reach = std::max(reach, Vec3d(fromEye.X, fromEye.Y, fromEye.Z).Magnitude() / std::abs(fromEye.W));
    }
    const Vec2d coordinates = ApertureCoordinates(frame, camera.Position);
    const float alongRight = std::max(std::abs(coordinates.X) - frame.HalfExtents.X, 0.0f);
    const float alongUp = std::max(std::abs(coordinates.Y) - frame.HalfExtents.Y, 0.0f);
    const float acrossPlane = ApertureSignedDistance(frame, camera.Position);
    return alongRight * alongRight + alongUp * alongUp + acrossPlane * acrossPlane <= reach * reach;
}

bool EyeInApertureOpening(const ApertureFrame& frame, const Vec3d& eye)
{
    return ClassifyApertureSide(frame, eye) == ApertureSide::On
        && InsideApertureRectangle(frame, ApertureCoordinates(frame, eye), 0.0f);
}

std::optional<Vec3d> ScreenSideBehindAperture(const Mat4& viewProjection, const ApertureFrame& frame)
{
    // Clip x, y and w are linear in a direction, and a pixel's has w > 0: the line through
    // the images of the plane's axes splits the screen by the sign of direction . normal.
    const auto image = [&](const Vec3d& direction) {
        const Vec4 clip = viewProjection * Vec4(direction.X, direction.Y, direction.Z, 0.0f);
        return Vec3d(clip.X, clip.Y, clip.W);
    };
    const Vec3d line = image(frame.Right).Cross(image(frame.Up));
    const float scale = line.Dot(image(frame.Normal));
    if (!std::isfinite(scale) || std::abs(scale) <= 1.0e-12f)
        return std::nullopt;
    return line / scale;
}

PixelRect ScissorForBounds(const NdcBounds& bounds, RenderExtent extent)
{
    if (extent.IsEmpty() || bounds.IsEmpty())
        return PixelRect{};
    const auto width = static_cast<float>(extent.Width);
    const auto height = static_cast<float>(extent.Height);
    const float minX = bounds.WholeView ? -1.0f : bounds.Min[0];
    const float minY = bounds.WholeView ? -1.0f : bounds.Min[1];
    const float maxX = bounds.WholeView ? 1.0f : bounds.Max[0];
    const float maxY = bounds.WholeView ? 1.0f : bounds.Max[1];
    const float left = std::clamp(std::floor((minX * 0.5f + 0.5f) * width) - 1.0f, 0.0f, width);
    const float top = std::clamp(std::floor((minY * 0.5f + 0.5f) * height) - 1.0f, 0.0f, height);
    const float right = std::clamp(std::ceil((maxX * 0.5f + 0.5f) * width) + 1.0f, 0.0f, width);
    const float bottom = std::clamp(std::ceil((maxY * 0.5f + 0.5f) * height) + 1.0f, 0.0f, height);
    if (right <= left || bottom <= top)
        return PixelRect{};
    return PixelRect{ .X = static_cast<std::int32_t>(left),
                      .Y = static_cast<std::int32_t>(top),
                      .Width = static_cast<std::uint32_t>(right - left),
                      .Height = static_cast<std::uint32_t>(bottom - top) };
}

NdcBounds ScissorScreenBounds(const PixelRect& scissor, RenderExtent extent)
{
    if (extent.IsEmpty() || scissor.IsEmpty())
        return NdcBounds{};
    const auto ndc = [](float pixel, std::uint32_t length) { return pixel / static_cast<float>(length) * 2.0f - 1.0f; };
    const auto left = static_cast<float>(scissor.X);
    const auto top = static_cast<float>(scissor.Y);
    return NdcBounds{ .Min = { ndc(left, extent.Width), ndc(top, extent.Height) },
                      .Max = { ndc(left + static_cast<float>(scissor.Width), extent.Width),
                               ndc(top + static_cast<float>(scissor.Height), extent.Height) } };
}

RenderExtent LinkedViewTargetExtent(RenderExtent main, float scale)
{
    if (main.IsEmpty())
        return RenderExtent{};
    const float clampedScale = std::isfinite(scale)
        ? std::clamp(scale, LinkedViewTargetSize::kMinScale, LinkedViewTargetSize::kMaxScale)
        : LinkedViewTargetSize::kMaxScale;
    const auto side = [&](std::uint32_t length) {
        const auto scaled = static_cast<std::uint32_t>(std::lround(static_cast<float>(length) * clampedScale));
        return std::clamp(scaled, LinkedViewTargetSize::kMinSide, LinkedViewTargetSize::kMaxSide);
    };
    return RenderExtent{ side(main.Width), side(main.Height) };
}
