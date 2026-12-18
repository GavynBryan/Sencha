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
    float ArithmeticMargin = 0.0f;
    float FixedPointMargin = 0.0f;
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

// How far toward the eye the surface is drawn, each in the unit of what it covers, so that it wins
// over a wall it lies flat on: docs/renderer/linked-views.md, "The surface".
struct LinkedViewSurfaceDepthBias
{
    static constexpr float UnitRoundoff = 0x1p-24f;
    // The vertex shader's arithmetic: a fraction of the terms clip z is summed from.
    static constexpr float ArithmeticTermsFraction = 64.0f * UnitRoundoff;
    // A fixed-point depth format: steps of it. Nothing for a float format.
    static constexpr float FixedPointDepthSteps = 8.0f;
    // The subpixel grid: a fraction of the depth's change across one pixel, taken by the rasterizer.
    static constexpr float PixelSlopeFraction = 0.1f;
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
