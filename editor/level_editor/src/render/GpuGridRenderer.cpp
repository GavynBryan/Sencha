#include "GpuGridRenderer.h"

#include "viewport/EditorViewport.h"

#include <render/EyeRelativeViewProjection.h>
#include <shaders/kGridVertSpv.h>
#include <shaders/kGridFragSpv.h>

#include <algorithm>
#include <span>

namespace
{
struct GridPushConstants
{
    Mat4  EyeRelativeViewProj; // 64 bytes — transposed for GLSL column-major
    Vec3d CenterFromEye;   // 12 bytes
    float HalfExtent;      //  4 bytes
    Vec3d AxisU;           // 12 bytes
    float Spacing;         //  4 bytes
    Vec3d AxisV;           // 12 bytes
    float SubdivSpacing;   //  4 bytes
    Vec3d GridForward;     // 12 bytes — camera heading projected onto the plane
    float FadeEnd;         //  4 bytes
    Vec3d OriginFromEye;   // 12 bytes — lattice phase + axis-line anchor (the grid frame origin)
    float Pad0;            //  4 bytes
    Vec4  Style;           // 16 bytes — cvar look knobs: cellPx, opacity, brightness, fadeStart
    // Total = 160 bytes
};
static_assert(sizeof(GridPushConstants) == 160, "GridPushConstants must be exactly 160 bytes");

// Below this in-plane heading length the camera looks essentially straight down the
// plane normal: no horizon to fade toward, so the heading is left zero (uniform grid).
constexpr float kMinHeadingLen = 1e-4f;
}

void GpuGridRenderer::Setup(const RendererServices& services)
{
    BufferlessPassConfig config;
    config.Name = "Editor/Grid";
    config.VertexSpirv = { kGridVertSpv, kGridVertSpvWordCount };
    config.FragmentSpirv = { kGridFragSpv, kGridFragSpvWordCount };
    config.VertexCount = 6;
    config.PushConstantBytes = sizeof(GridPushConstants);
    config.DepthTest = true;
    config.Blend.BlendEnable = true;
    config.Blend.SrcColor = VK_BLEND_FACTOR_SRC_ALPHA;
    config.Blend.DstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    config.Blend.ColorOp = VK_BLEND_OP_ADD;
    // Alpha stays "over" like the color: the viewport target is composited as an
    // opaque image, so a grid fragment must never lower the target's alpha.
    config.Blend.SrcAlpha = VK_BLEND_FACTOR_ONE;
    config.Blend.DstAlpha = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    config.Blend.AlphaOp = VK_BLEND_OP_ADD;
    (void)Pass.Setup(services, config);
}

void GpuGridRenderer::DrawViewport(const FrameContext& frame,
                                   const EditorViewport& viewport,
                                   const CameraRenderData& camera,
                                   const GridSettings& gridSettings,
                                   const GridStyle& style)
{
    const GridPlane grid = viewport.GetGrid(gridSettings);

    const bool perspective =
        viewport.Camera.ActiveMode == EditorCamera::Mode::Perspective;

    const Vec3d gridCenter = perspective
        ? grid.Project(viewport.Camera.Position)
        : viewport.Camera.OrthoCenter;

    const float subdivSpacing = grid.Spacing
        / static_cast<float>(std::max(grid.Subdivisions, 1u));

    // Camera heading projected onto the grid plane; the shader fades distance measured
    // along it so the fade front stays parallel to the horizon instead of curving into
    // a bowl. Left zero in ortho / looking straight down, where there is no horizon —
    // the shader then leaves the grid uniform (its fade metric collapses to zero).
    // The grid fades out toward the far plane (its quad already spans the camera's Far),
    // so the visible reach tracks how far the camera can see rather than its height above
    // the plane: a low, grazing view is exactly when you want to see far. Ortho leaves
    // metric at 0, so the grid stays uniform and unfaded.
    Vec3d gridForward{};
    const float fadeEnd = viewport.Camera.Far;
    if (perspective)
    {
        const Vec3d planeNormal = grid.AxisU.Cross(grid.AxisV).Normalized();
        const Vec3d forward     = viewport.Camera.GetForwardVector();
        const Vec3d inPlane     = forward - planeNormal * forward.Dot(planeNormal);
        if (inPlane.Magnitude() > kMinHeadingLen)
            gridForward = inPlane.Normalized();
    }

    GridPushConstants push{};
    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    const Vec3d eye{ eyeView.Eye.X, eyeView.Eye.Y, eyeView.Eye.Z };
    push.EyeRelativeViewProj = eyeView.Matrix;
    push.CenterFromEye = gridCenter - eye;
    push.HalfExtent    = viewport.Camera.Far;
    push.AxisU         = grid.AxisU;
    push.Spacing       = grid.Spacing;
    push.AxisV         = grid.AxisV;
    push.SubdivSpacing = subdivSpacing;
    push.GridForward   = gridForward;
    push.FadeEnd       = fadeEnd;
    push.OriginFromEye = grid.Origin - eye;
    push.Style         = Vec4{ style.CellPx, style.Opacity, style.Brightness, style.FadeStart };

    Pass.Draw(frame, viewport.Region(), std::as_bytes(std::span{ &push, 1 }));
}
