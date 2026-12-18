#include "GpuGridRenderer.h"

#include "viewport/EditorViewport.h"

#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/EyeRelativeViewProjection.h>
#include <shaders/kGridVertSpv.h>
#include <shaders/kGridFragSpv.h>

#include <algorithm>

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
    Device    = services.Device->GetDevice();
    Shaders   = services.Shaders;
    Pipelines = services.Pipelines;

    VertexShader   = Shaders->CreateModuleFromSpirv(kGridVertSpv, kGridVertSpvWordCount, "Grid vertex");
    FragmentShader = Shaders->CreateModuleFromSpirv(kGridFragSpv, kGridFragSpvWordCount, "Grid fragment");

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcRange.offset     = 0;
    pcRange.size       = sizeof(GridPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges    = &pcRange;

    vkCreatePipelineLayout(Device, &layoutInfo, nullptr, &PipelineLayout);
}

void GpuGridRenderer::DrawViewport(VkCommandBuffer cmd,
                                   const EditorViewport& viewport,
                                   const CameraRenderData& camera,
                                   const GridSettings& gridSettings,
                                   const GridStyle& style,
                                   VkExtent2D targetExtent,
                                   VkFormat colorFormat,
                                   VkFormat depthFormat)
{
    const float vpWidth  = viewport.RegionMax.X - viewport.RegionMin.X;
    const float vpHeight = viewport.RegionMax.Y - viewport.RegionMin.Y;
    if (vpWidth <= 1.0f || vpHeight <= 1.0f)
        return;
    if (PipelineLayout == VK_NULL_HANDLE)
        return;

    // Lazy pipeline creation — invalidated if formats change.
    if (Pipeline == VK_NULL_HANDLE || CachedColor != colorFormat || CachedDepth != depthFormat)
    {
        ColorBlendAttachmentDesc blend{};
        blend.BlendEnable = true;
        blend.SrcColor    = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.DstColor    = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.ColorOp     = VK_BLEND_OP_ADD;
        // Alpha stays "over" like the color: the viewport target is composited
        // as an opaque image, so a grid fragment must never lower the target's
        // alpha to its own coverage (that let whatever the panel painted
        // behind the image bleed through the horizon).
        blend.SrcAlpha    = VK_BLEND_FACTOR_ONE;
        blend.DstAlpha    = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.AlphaOp     = VK_BLEND_OP_ADD;

        GraphicsPipelineDesc desc{};
        desc.VertexShader   = VertexShader;
        desc.FragmentShader = FragmentShader;
        desc.Layout         = PipelineLayout;
        desc.CullMode       = VK_CULL_MODE_NONE;
        desc.FrontFace      = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        desc.DepthTest      = true;
        desc.DepthWrite     = false;
        desc.DepthCompare   = VK_COMPARE_OP_LESS_OR_EQUAL;
        desc.ColorBlend     = { blend };
        desc.ColorFormats   = { colorFormat };
        desc.DepthFormat    = depthFormat;

        Pipeline      = Pipelines->GetGraphicsPipeline(desc);
        CachedColor   = colorFormat;
        CachedDepth   = depthFormat;
    }

    if (Pipeline == VK_NULL_HANDLE)
        return;

    // --- viewport-region-local scissor + viewport transform -----------------

    const int32_t  offX = static_cast<int32_t>(viewport.RegionMin.X);
    const int32_t  offY = static_cast<int32_t>(viewport.RegionMin.Y);
    const uint32_t endX = std::min(targetExtent.width,
                                   static_cast<uint32_t>(viewport.RegionMax.X));
    const uint32_t endY = std::min(targetExtent.height,
                                   static_cast<uint32_t>(viewport.RegionMax.Y));

    VkRect2D scissor{};
    scissor.offset = { offX, offY };
    scissor.extent = {
        endX > static_cast<uint32_t>(offX) ? endX - static_cast<uint32_t>(offX) : 0u,
        endY > static_cast<uint32_t>(offY) ? endY - static_cast<uint32_t>(offY) : 0u,
    };
    if (scissor.extent.width == 0 || scissor.extent.height == 0)
        return;

    VkViewport vkViewport{};
    vkViewport.x        = static_cast<float>(offX);
    vkViewport.y        = static_cast<float>(offY);
    vkViewport.width    = vpWidth;
    vkViewport.height   = vpHeight;
    vkViewport.minDepth = 0.0f;
    vkViewport.maxDepth = 1.0f;

    // --- camera + grid push constants ----------------------------------------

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

    // --- record draw ----------------------------------------------------------

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, Pipeline);
    vkCmdSetViewport(cmd, 0, 1, &vkViewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, PipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(push), &push);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

void GpuGridRenderer::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
        VertexShader   = {};
        FragmentShader = {};
    }

    if (Device != VK_NULL_HANDLE && PipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
        PipelineLayout = VK_NULL_HANDLE;
    }

    Pipeline     = VK_NULL_HANDLE;
    CachedColor  = VK_FORMAT_UNDEFINED;
    CachedDepth  = VK_FORMAT_UNDEFINED;
    Shaders      = nullptr;
    Pipelines    = nullptr;
    Device       = VK_NULL_HANDLE;
}
