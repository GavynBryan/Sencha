#include "GpuGridRenderer.h"

#include "viewport/EditorViewport.h"

#include <graphics/vulkan/PushConstantLimit.h>
#include <render/EyeRelativeViewProjection.h>
#include <shaders/kGridVertSpv.h>
#include <shaders/kGridFragSpv.h>

#include <cstddef>
#include <span>

namespace
{
// Mirrors GridPC in grid_push.glsli.
struct GridPushConstants
{
    Mat4 EyeRelativeViewProj;
    Vec3d AxisU;
    float Spacing;
    Vec3d AxisV;
    float Reach;
    Vec3d OriginFromEye;
    float PlaneFromEye;
    Vec4 Style;
};
static_assert(offsetof(GridPushConstants, Spacing) == 76);
static_assert(offsetof(GridPushConstants, Reach) == 92);
static_assert(offsetof(GridPushConstants, PlaneFromEye) == 108);
static_assert(offsetof(GridPushConstants, Style) == 112);
static_assert(sizeof(GridPushConstants) == 128);
static_assert(sizeof(GridPushConstants) <= kGuaranteedPushConstantBytes);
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
    const bool perspective = viewport.Camera.ActiveMode == EditorCamera::Mode::Perspective;
    // Perspective draws on the grid plane; ortho on a parallel plane through the view's centre, the square under the eye.
    const Vec3d drawnPlanePoint = perspective ? grid.Origin : viewport.Camera.OrthoCenter;
    const Vec3d gridNormal = grid.AxisU.Cross(grid.AxisV).Normalized();

    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    const Vec3d eye{ eyeView.Eye.X, eyeView.Eye.Y, eyeView.Eye.Z };
    GridPushConstants push{};
    push.EyeRelativeViewProj = eyeView.Matrix;
    push.AxisU = grid.AxisU;
    push.Spacing = grid.Spacing;
    push.AxisV = grid.AxisV;
    // The square spans the camera's far distance, where the horizon fade also ends.
    push.Reach = viewport.Camera.Far;
    push.OriginFromEye = grid.Origin - eye;
    push.PlaneFromEye = (drawnPlanePoint - eye).Dot(gridNormal);
    push.Style = Vec4{ style.CellPx, style.Opacity, style.Brightness, style.FadeStart };

    Pass.Draw(frame, viewport.Region(), std::as_bytes(std::span{ &push, 1 }));
}
