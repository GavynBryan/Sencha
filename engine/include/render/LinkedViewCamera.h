#pragma once

#include <graphics/RenderExtent.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/ScreenBounds.h>
#include <render/extract/Camera.h>

#include <cstdint>
#include <optional>

// The camera a linked view is drawn from, and the screen geometry it draws into.
// Pure functions over explicit values. docs/renderer/linked-views.md.

// The near distance, metres, assumed when a projection names none of its own.
inline constexpr float kLinkedViewMinPlaneDistance = 0.01f;

// The near plane's distance a Vulkan projection (perspective or orthographic)
// was built with, or kLinkedViewMinPlaneDistance when it reads as none.
[[nodiscard]] float NearPlaneDistance(const Mat4& projection);

// `projection` with its near plane replaced by `viewPlane`, a view-space plane
// (normal xyz, offset w) whose positive side is kept. Depth stays [0, 1]; the far
// plane tilts to pass through the far corner opposite the new near plane.
[[nodiscard]] Mat4 MakeObliqueProjection(const Mat4& projection, const Vec4& viewPlane);

// The view-space form of a world plane (normal, offset) under `view`.
[[nodiscard]] Vec4 ViewSpacePlane(const Mat4& view, const Vec3d& normal, float offset);

// `main` carried through `mapping` with `far`'s plane as its near plane, or main's
// own when the eye is nearer the plane than that, as the eye will see it once
// across. It excludes no entity: through a link the eye sees whoever stands there,
// except back at its own rig (LooksBackAtTheRig).
[[nodiscard]] CameraRenderData CarryCameraThroughLink(const CameraRenderData& main, const Transform3f& mapping,
                                                      const ApertureFrame& far);

// The four corners of an aperture's rectangle in world space.
struct ApertureCorners
{
    Vec3d Points[4];
};
[[nodiscard]] ApertureCorners CornersOf(const ApertureFrame& frame);

// Where the aperture's rectangle lands on screen under `viewProjection`.
[[nodiscard]] NdcBounds ApertureScreenBounds(const ApertureFrame& frame, const Mat4& viewProjection);

// The share of the screen `bounds` covers once clipped to it, 0 to 1.
[[nodiscard]] float ScreenAreaFraction(const NdcBounds& bounds);

// Whether the camera's near plane can reach the rectangle: the eye is within the
// distance to the near plane's corners of some point of it.
[[nodiscard]] bool NearVolumeTouches(const CameraRenderData& camera, const ApertureFrame& frame);

// Whether `eye` is on the aperture's plane (`ApertureTolerance::PlaneSide`) inside
// its rectangle: stepping through, the opening is its whole view.
[[nodiscard]] bool EyeInApertureOpening(const ApertureFrame& frame, const Vec3d& eye);

// The line (a, b, c) in normalized device coordinates on whose negative side,
// a x + b y + c < 0, the rays of `viewProjection`'s eye head behind the
// aperture's plane. Nullopt when the view's rays are parallel (orthographic).
[[nodiscard]] std::optional<Vec3d> ScreenSideBehindAperture(const Mat4& viewProjection, const ApertureFrame& frame);

// A rectangle in pixels of a target `extent`, origin top left.
struct PixelRect
{
    std::int32_t X = 0;
    std::int32_t Y = 0;
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;

    [[nodiscard]] bool IsEmpty() const { return Width == 0 || Height == 0; }
    friend bool operator==(const PixelRect&, const PixelRect&) = default;
};

// The pixels of `extent` holding `bounds`, grown by one pixel and clipped to it.
[[nodiscard]] PixelRect ScissorForBounds(const NdcBounds& bounds, RenderExtent extent);

// What a linked view's target is sized from: the main target's extent times
// `scale`, each side clamped to [kMinSide, kMaxSide]. Zero when the main extent is.
struct LinkedViewTargetSize
{
    static constexpr std::uint32_t kMinSide = 16;
    static constexpr std::uint32_t kMaxSide = 4096;
    static constexpr float kMinScale = 0.25f;
    static constexpr float kMaxScale = 1.0f;
};
[[nodiscard]] RenderExtent LinkedViewTargetExtent(RenderExtent main, float scale);
