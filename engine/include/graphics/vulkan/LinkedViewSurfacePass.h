#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/LinkedViewFrame.h>

#include <cstdint>
#include <span>

class GpuFrameScratch;
struct CameraRenderData;
class VulkanBufferService;
class VulkanDescriptorCache;

// Mirrored by the push block in linked_view_surface.{vert,frag}.glsl.
struct LinkedViewSurfacePushConstants
{
    Mat4 EyeRelativeViewProjection;
    Vec4 Eye;
    Vec2d InverseExtent;
    float RoundingMargin = 0.0f;
    float FormatMargin = 0.0f;
};

struct LinkedViewSurfaceDrawResult
{
    std::uint32_t Drawn = 0;
    std::uint32_t DrawCalls = 0;
};

enum class LinkedViewSurfaceNearPlane : std::uint8_t
{
    Clamp,
    Clip,
};

// How far in front of its plane the surface draws, so that it wins over a wall it lies flat on:
// docs/renderer/linked-views.md, "The surface". The vertex shader adds the first two.
struct LinkedViewSurfaceDepthBias
{
    // Of the terms clip z is summed from.
    static constexpr float Rounding = 0x1p-18f;
    // Of a fixed-point depth format's step.
    static constexpr float FormatSteps = 8.0f;
    // The rasterizer's, of the depth's change across a pixel.
    static constexpr float Slope = -0.1f;
};

[[nodiscard]] GraphicsPipelineDesc LinkedViewSurfacePipelineState(LinkedViewSurfaceNearPlane nearPlane);

// Draws the surfaces linked views are seen on, with depth: a view's target sampled
// where each fragment lands, or a flat colour. docs/renderer/linked-views.md,
// "The surface".
class LinkedViewSurfacePass
{
public:
    void Setup(const RendererServices& services);
    [[nodiscard]] LinkedViewSurfaceDrawResult Draw(const FrameContext& frame, const CameraRenderData& camera,
                                                   LinkedViewSurfaceNearPlane nearPlane,
                                                   std::span<const LinkedViewSurfaceInstance> surfaces);
    void Teardown();

private:
    [[nodiscard]] bool EnsurePipeline(const FrameContext& frame);

    VulkanPipelineCache* Pipelines = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    VulkanDescriptorCache* Descriptors = nullptr;
    VulkanBufferService* Buffers = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    Logger* Log = nullptr;
    VkDevice Device = VK_NULL_HANDLE;

    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
    PipelineVariantSet<2, AttachmentFormatKey> Variants;
};
