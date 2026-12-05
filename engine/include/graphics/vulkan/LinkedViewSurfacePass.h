#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/LinkedViewFrame.h>

#include <cstdint>
#include <span>

class GpuFrameScratch;
class VulkanBufferService;
class VulkanDescriptorCache;

// Mirrored by the push block in linked_view_surface.{vert,frag}.glsl.
struct LinkedViewSurfacePushConstants
{
    Mat4 ViewProjection;
    // One over the target's width and height in xy.
    Vec4 InverseExtent;
};

struct LinkedViewSurfaceDrawResult
{
    std::uint32_t Drawn = 0;
    std::uint32_t DrawCalls = 0;
};

// Draws the surfaces linked views are seen on, testing and writing depth: a
// view's target sampled where each fragment lands, or a flat colour. Its own
// pipeline, so the forward shaders know nothing of links.
// docs/renderer/linked-views.md, "The surface".
class LinkedViewSurfacePass
{
public:
    void Setup(const RendererServices& services);
    [[nodiscard]] LinkedViewSurfaceDrawResult Draw(const FrameContext& frame, const Mat4& viewProjection,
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
    PipelineVariantSet<1, AttachmentFormatKey> Pipeline;
};
