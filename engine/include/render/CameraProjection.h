#pragma once

#include <math/ClipDepth.h>
#include <math/Mat.h>
#include <math/Quat.h>
#include <math/Vec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

//=============================================================================
// Vulkan clip-space projections
//
// The one definition of the renderer's clip-space convention, shared by the
// game camera, the editor viewports, and the material preview. Every projection
// that feeds a Vulkan pipeline comes from here.
//
// The convention, recorded in docs/renderer/vulkan-backend.md:
//
//   - Y is flipped in the projection rather than by a negative-height viewport,
//     because Vulkan NDC has +Y pointing down.
//   - Depth is math/ClipDepth.h's: near at kNearPlaneDepth, far at
//     kFarPlaneDepth. Passes take the state that matches from
//     graphics/vulkan/DepthState.h.
//=============================================================================

// The clip z and w rows of a perspective projection; its x and y rows are left zero.
[[nodiscard]] inline Mat4 MakePerspectiveDepthRows(float nearPlane, float farPlane)
{
    Mat4 result;
    result[2][2] = nearPlane / (farPlane - nearPlane);
    result[2][3] = (farPlane * nearPlane) / (farPlane - nearPlane);
    result[3][2] = -1.0f;
    return result;
}

// What a projection's depth is made from, perspective or orthographic: its clip z row's z and w
// terms, then its clip w row's. Enough to turn a depth into a distance and back.
[[nodiscard]] inline std::array<float, 4> DepthTermsOf(const Mat4& projection)
{
    return { projection[2][2], projection[2][3], projection[3][2], projection[3][3] };
}

// Whether things look smaller farther off.
[[nodiscard]] inline bool HasPerspective(const Mat4& projection)
{
    return projection[3][2] != 0.0f;
}

[[nodiscard]] inline Mat4 MakeVulkanPerspective(float fovYRadians,
                                                float aspect,
                                                float nearPlane,
                                                float farPlane)
{
    const float tanHalfFov = std::tan(fovYRadians * 0.5f);
    Mat4 result = MakePerspectiveDepthRows(nearPlane, farPlane);
    result[0][0] = 1.0f / (aspect * tanHalfFov);
    result[1][1] = -1.0f / tanHalfFov;
    return result;
}

// A perspective whose window need not be centred on the way it looks: each side is the slope of the rays along it,
// metres aside for each metre forward.
[[nodiscard]] inline Mat4 MakeVulkanOffCentrePerspective(float leftSlope,
                                                         float rightSlope,
                                                         float bottomSlope,
                                                         float topSlope,
                                                         float nearPlane,
                                                         float farPlane)
{
    const float width = rightSlope - leftSlope;
    const float height = topSlope - bottomSlope;
    Mat4 result = MakePerspectiveDepthRows(nearPlane, farPlane);
    result[0][0] = 2.0f / width;
    result[0][2] = (rightSlope + leftSlope) / width;
    result[1][1] = -2.0f / height;
    result[1][2] = -(topSlope + bottomSlope) / height;
    return result;
}

[[nodiscard]] inline Mat4 MakeVulkanOrthographic(float left,
                                                 float right,
                                                 float bottom,
                                                 float top,
                                                 float nearPlane,
                                                 float farPlane)
{
    Mat4 result = Mat4::Identity();
    result[0][0] = 2.0f / (right - left);
    result[1][1] = -2.0f / (top - bottom);
    result[2][2] = 1.0f / (farPlane - nearPlane);
    result[0][3] = -(right + left) / (right - left);
    // Positive, unlike the X term: the Y flip negates the whole row, scale and
    // translation together. Every caller so far passes a volume centred on Y,
    // where this term is zero and the sign cannot be observed -- an off-centre
    // ortho view (a panned viewport, a shadow cascade) is what reveals it.
    result[1][3] = (top + bottom) / (top - bottom);
    result[2][3] = farPlane / (farPlane - nearPlane);
    return result;
}

// Where a world-space direction lands in a `width` by `height` pixel viewport,
// origin top left, seen from a view facing `rotation` through a vertical field of
// view: the projection a perspective camera draws with, taken to infinity, so
// the view's position and its near and far planes play no part. Nullopt for a
// direction at or behind the view's plane. What lays a reticle or a marker on
// a frame where the frame's own camera would draw it.
[[nodiscard]] inline std::optional<Vec2d> ProjectDirectionToViewport(const Quatf& rotation,
                                                                     float fovYRadians,
                                                                     float width,
                                                                     float height,
                                                                     const Vec3d& direction)
{
    const Vec3d local = rotation.Inverse().RotateVector(direction);
    const Mat4 projection = MakeVulkanPerspective(fovYRadians, width / height, 1.0f, 2.0f);
    // A direction is a point at infinity: w is zero, so depth never enters.
    const Vec4 clip = projection * Vec4{ local.X, local.Y, local.Z, 0.0f };
    if (!(clip.W > 1.0e-6f))
        return std::nullopt;
    return Vec2d{ (clip.X / clip.W + 1.0f) * 0.5f * width, (clip.Y / clip.W + 1.0f) * 0.5f * height };
}

struct ViewportRect
{
    Vec2d Offset;
    Vec2d Size;
};

enum class ViewportPlacement : std::uint8_t
{
    Visible,
    OutsideViewport,
    BehindCamera,
};

struct ViewportProjection
{
    ViewportPlacement Placement = ViewportPlacement::BehindCamera;
    Vec2d Position;
    Vec2d Normalized;
    float ViewDepth = 0.0f;
    Vec2d EdgeDirection;
};

// Pass the presented frame's matrices, not ones built from the camera entity.
[[nodiscard]] inline ViewportProjection ProjectWorldPointToViewport(const Mat4& view,
                                                                    const Mat4& projection,
                                                                    const ViewportRect& viewport,
                                                                    const Vec3d& point)
{
    const Vec4 inView = view * Vec4{ point.X, point.Y, point.Z, 1.0f };
    const Vec4 clip = projection * inView;

    ViewportProjection result;
    result.ViewDepth = -inView.Z;

    // |w|, not w: dividing by a negative w mirrors the projection behind the camera.
    const float w = std::max(std::abs(clip.W), 1.0e-6f);
    const Vec2d ndc{ clip.X / w, clip.Y / w };
    const Vec2d onScreen{ ndc.X * viewport.Size.X, ndc.Y * viewport.Size.Y };
    const float length = onScreen.Magnitude();
    if (length > 1.0e-6f)
        result.EdgeDirection = onScreen / length;

    if (!(result.ViewDepth > 0.0f))
        return result;

    result.Normalized = Vec2d{ (ndc.X + 1.0f) * 0.5f, (ndc.Y + 1.0f) * 0.5f };
    result.Position = Vec2d{ viewport.Offset.X + result.Normalized.X * viewport.Size.X,
                             viewport.Offset.Y + result.Normalized.Y * viewport.Size.Y };
    const bool inside = ndc.X >= -1.0f && ndc.X <= 1.0f && ndc.Y >= -1.0f && ndc.Y <= 1.0f
                     && IsBetweenDepthPlanes(clip.Z / w);
    result.Placement = inside ? ViewportPlacement::Visible : ViewportPlacement::OutsideViewport;
    return result;
}

[[nodiscard]] inline Mat4 ViewRotation(const Mat4& view)
{
    Mat4 rotation = view;
    rotation[0][3] = 0.0f;
    rotation[1][3] = 0.0f;
    rotation[2][3] = 0.0f;
    return rotation;
}

// Maps a clip-space position back to the world-space *direction* it was seen
// along, for anything shaded by where the eye is looking rather than by where a
// surface is: the background gradient today, a cubemap or an atmosphere later.
//
// The view matrix's translation is dropped before inverting, so what comes back
// out is a direction rather than a point. Keeping the translation would make
// the result move with the camera, which for a background means the sky slides
// as the player walks.
//
// The Y flip lives in the projection (see above), so it inverts along with it:
// clip y = -1 is the top of the screen and must reconstruct to a direction
// above the horizon. Nothing else in the pipeline would catch that being
// backwards.
[[nodiscard]] inline Mat4 MakeInverseSkyViewProjection(const Mat4& view,
                                                       const Mat4& projection)
{
    return (projection * ViewRotation(view)).Inverse();
}
