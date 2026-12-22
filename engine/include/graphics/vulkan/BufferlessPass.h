#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <math/geometry/2d/Rect2d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

struct BufferlessPassConfig
{
    const char* Name = "";
    // Empty: the shared triangle that covers the viewport, its [0,1] position at location 0.
    std::span<const std::uint32_t> VertexSpirv;
    std::span<const std::uint32_t> FragmentSpirv;
    std::uint32_t VertexCount = 3;
    // The one input, seen by both shaders. Setup fails without one, or with one over kGuaranteedPushConstantBytes.
    std::uint32_t PushConstantBytes = 0;
    // Tests against the scope's depth attachment; depth is never written.
    bool DepthTest = false;
    ColorBlendAttachmentDesc Blend{}; // default = opaque
};

// Draws vertices a shader makes from gl_VertexIndex, with one push constant
// block and no buffers or descriptor sets: docs/renderer/features-and-passes.md.
class BufferlessPass
{
public:
    // False leaves the pass inert.
    [[nodiscard]] bool Setup(const RendererServices& services, const BufferlessPassConfig& config);
    void Teardown();

    // Draw does this itself; calling it at load moves the compile off the first frame.
    bool EnsurePipeline(const AttachmentFormatKey& formats);

    void Draw(const FrameContext& frame, const VkViewport& viewport, const VkRect2D& scissor,
              std::span<const std::byte> push);
    // Maps the pass onto `region` of the target, in pixels, and clips it there.
    void Draw(const FrameContext& frame, const Rect2d& region, std::span<const std::byte> push);

private:
    BufferlessPassConfig Config;
    VkDevice Device = VK_NULL_HANDLE;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;
    PipelineVariantSet<1, AttachmentFormatKey> Pipeline;
    // Not tried again until the formats change.
    std::optional<AttachmentFormatKey> FailedFormats;
};
